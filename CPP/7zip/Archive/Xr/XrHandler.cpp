#include "StdAfx.h"
#include "Common/ComTry.h"
#include "Common/StringConvert.h"
#include "Windows/PropVariant.h"
#include "7zCrc.h"
#include "XrHandler.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace NArchive {
namespace NXr {

static const Byte kProps[] = { kpidPath, kpidSize, kpidPackSize, kpidCRC, kpidIsDir };

enum
{
    kpidFormat = kpidUserDefined,
    kpidMode = kpidUserDefined + 1
};

static const CStatProp kArcProps[] =
{
    { "Format", kpidFormat, VT_BSTR },
    { "Mode", kpidMode, VT_BSTR }
};

IMP_IInArchive_Props
IMP_IInArchive_ArcProps_WITH_NAME

struct CChunk
{
    UInt32 Id;
    UInt64 DataOffset;
    UInt32 Size;
};

static inline UInt16 ReadLE16(const Byte *p)
{
    return (UInt16)p[0] | ((UInt16)p[1] << 8);
}

static inline UInt32 ReadLE32(const Byte *p)
{
    return (UInt32)p[0] | ((UInt32)p[1] << 8) | ((UInt32)p[2] << 16) | ((UInt32)p[3] << 24);
}

static inline void WriteLE16(std::vector<Byte> &out, UInt16 value)
{
    out.push_back((Byte)(value & 0xFF));
    out.push_back((Byte)((value >> 8) & 0xFF));
}

static inline void WriteLE32(std::vector<Byte> &out, UInt32 value)
{
    out.push_back((Byte)(value & 0xFF));
    out.push_back((Byte)((value >> 8) & 0xFF));
    out.push_back((Byte)((value >> 16) & 0xFF));
    out.push_back((Byte)((value >> 24) & 0xFF));
}

static inline void WriteLEFloat(std::vector<Byte> &out, float value)
{
    UInt32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    WriteLE32(out, bits);
}

static bool AppendChunk(std::vector<Byte> &out, UInt32 id, const std::vector<Byte> &data)
{
    if (data.size() > (size_t)UINT32_MAX)
        return false;
    WriteLE32(out, id);
    WriteLE32(out, (UInt32)data.size());
    out.insert(out.end(), data.begin(), data.end());
    return true;
}

static bool AppendChunk(std::vector<Byte> &out, UInt32 id, const Byte *data, size_t size)
{
    if (size > (size_t)UINT32_MAX)
        return false;
    WriteLE32(out, id);
    WriteLE32(out, (UInt32)size);
    out.insert(out.end(), data, data + size);
    return true;
}

static inline float ReadLEFloat(const Byte *p)
{
    const UInt32 bits = ReadLE32(p);
    float v = 0;
    memcpy(&v, &bits, sizeof(float));
    return v;
}

static HRESULT SeekAbs(IInStream *stream, UInt64 offset)
{
    UInt64 newPos = 0;
    return stream->Seek((Int64)offset, STREAM_SEEK_SET, &newPos);
}

static HRESULT GetStreamSize(IInStream *stream, UInt64 &sizeOut)
{
    UInt64 cur = 0, end = 0;
    RINOK(stream->Seek(0, STREAM_SEEK_CUR, &cur));
    RINOK(stream->Seek(0, STREAM_SEEK_END, &end));
    RINOK(stream->Seek((Int64)cur, STREAM_SEEK_SET, &cur));
    sizeOut = end;
    return S_OK;
}

static HRESULT ReadExact(IInStream *stream, void *data, size_t size)
{
    Byte *dst = (Byte *)data;
    size_t remaining = size;
    while (remaining != 0)
    {
        UInt32 processed = 0;
        RINOK(stream->Read(dst, (UInt32)remaining, &processed));
        if (processed == 0)
            return S_FALSE;
        dst += processed;
        remaining -= processed;
    }
    return S_OK;
}

static HRESULT WriteAll(ISequentialOutStream *out, const void *data, size_t size)
{
    const Byte *src = (const Byte *)data;
    size_t remaining = size;
    while (remaining != 0)
    {
        const UInt32 cur = (UInt32)std::min<size_t>(remaining, 1 << 20);
        UInt32 written = 0;
        RINOK(out->Write(src, cur, &written));
        if (written != cur)
            return E_FAIL;
        src += written;
        remaining -= written;
    }
    return S_OK;
}

static HRESULT ReadAllFromSeqStream(ISequentialInStream *stream, std::vector<Byte> &data)
{
    data.clear();
    if (!stream)
        return E_INVALIDARG;
    Byte buf[1 << 15];
    while (true)
    {
        UInt32 processed = 0;
        RINOK(stream->Read(buf, sizeof(buf), &processed));
        if (processed == 0)
            break;
        data.insert(data.end(), buf, buf + processed);
    }
    return S_OK;
}

static void NormalizePath(UString &path)
{
    path.Replace(L'/', L'\\');
    while (!path.IsEmpty() && (path.Ptr()[0] == L'\\' || path.Ptr()[0] == L'/'))
        path.DeleteFrontal(1);
    while (!path.IsEmpty() && (path.Back() == L'\\' || path.Back() == L'/'))
        path.DeleteBack();
}

static UString PathFromAnsi(const std::string &pathA, const wchar_t *fallback)
{
    UString path = MultiByteToUnicodeString(pathA.c_str(), CP_ACP);
    NormalizePath(path);
    if (path.IsEmpty())
        path = fallback;
    return path;
}

static UString MakeIndexedName(const wchar_t *prefix, size_t index)
{
    std::wstring tmp(prefix);
    tmp += std::to_wstring((unsigned long long)index);
    return tmp.c_str();
}

static std::string PathToAnsi(const UString &path)
{
    AString a = UnicodeStringToMultiByte(path, CP_ACP);
    return std::string(a.Ptr(), a.Len());
}

static void NormalizePathA(std::string &path)
{
    std::replace(path.begin(), path.end(), '/', '\\');
    while (!path.empty() && (path.front() == '\\' || path.front() == '/'))
        path.erase(path.begin());
    while (!path.empty() && (path.back() == '\\' || path.back() == '/'))
        path.pop_back();
}

static bool StartsWithNoCaseAscii(const std::string &s, const char *prefix)
{
    const size_t n = strlen(prefix);
    if (s.size() < n)
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        char c1 = s[i];
        char c2 = prefix[i];
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + 32);
        if (c1 != c2)
            return false;
    }
    return true;
}

static bool EndsWithNoCaseAscii(const std::string &s, const char *suffix)
{
    const size_t n = strlen(suffix);
    if (s.size() < n)
        return false;
    const size_t start = s.size() - n;
    for (size_t i = 0; i < n; ++i)
    {
        char c1 = s[start + i];
        char c2 = suffix[i];
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + 32);
        if (c1 != c2)
            return false;
    }
    return true;
}

static bool ReadCStringAdv(const std::vector<Byte> &file, UInt64 &pos, UInt64 end, std::string &out)
{
    if (pos >= end || end > (UInt64)file.size())
        return false;
    UInt64 term = pos;
    while (term < end && file[(size_t)term] != 0)
        term++;
    if (term >= end)
        return false;
    out.assign((const char *)&file[(size_t)pos], (size_t)(term - pos));
    pos = term + 1;
    return true;
}

static std::string ReadFixedCString(const std::vector<Byte> &file, UInt64 pos, size_t width)
{
    if (pos > (UInt64)file.size() || width > (UInt64)file.size() - pos)
        return std::string();
    const char *ptr = (const char *)&file[(size_t)pos];
    size_t len = 0;
    while (len < width && ptr[len] != 0)
        len++;
    return std::string(ptr, len);
}

static bool ParseChunks(const std::vector<Byte> &file, UInt64 start, UInt64 size, std::vector<CChunk> &chunks)
{
    chunks.clear();
    const UInt64 fileSize = (UInt64)file.size();
    if (start > fileSize || size > fileSize - start)
        return false;
    const UInt64 end = start + size;
    UInt64 pos = start;
    while (pos < end)
    {
        if (end - pos < 8)
            return false;
        const UInt32 id = ReadLE32(&file[(size_t)pos]);
        const UInt32 chunkSize = ReadLE32(&file[(size_t)pos + 4]);
        pos += 8;
        if ((UInt64)chunkSize > end - pos)
            return false;
        CChunk ch;
        ch.Id = id;
        ch.DataOffset = pos;
        ch.Size = chunkSize;
        chunks.push_back(ch);
        pos += chunkSize;
    }
    return pos == end;
}

static const CChunk *FindChunkById(const std::vector<CChunk> &chunks, UInt32 id)
{
    for (size_t i = 0; i < chunks.size(); ++i)
        if (chunks[i].Id == id)
            return &chunks[i];
    return nullptr;
}

static std::string FormatFloatPrec(float value, int precision)
{
    if (!std::isfinite(value))
        value = 0.0f;
    std::ostringstream ss;
    ss.setf(std::ios::fmtflags(0), std::ios::floatfield);
    ss << std::setprecision(precision) << value;
    return ss.str();
}

static std::string FormatFloat(float value)
{
    return FormatFloatPrec(value, 15);
}

static void AddRawItem(CObjectVector<CItem> &items,
    const std::vector<Byte> &file,
    const UString &path,
    UInt64 dataOffset,
    UInt32 dataSize)
{
    CItem item;
    item.Path = path;
    item.Offset = dataOffset;
    item.Size = dataSize;
    item.PackSize = dataSize;
    item.Crc = (dataSize == 0) ? 0 : CrcCalc(&file[(size_t)dataOffset], (size_t)dataSize);
    item.IsVirtual = false;
    items.Add(item);
}

static void AddTextItem(CObjectVector<CItem> &items, const UString &path, const std::string &text)
{
    CItem item;
    item.Path = path;
    item.Size = text.size();
    item.PackSize = item.Size;
    item.IsVirtual = true;
    item.Data.assign(text.begin(), text.end());
    item.Crc = item.Data.empty() ? 0 : CrcCalc(item.Data.data(), item.Data.size());
    items.Add(item);
}

static void AddTextItem(CObjectVector<CItem> &items,
    const UString &path,
    const std::string &text,
    const std::vector<Byte> &sourceBytes)
{
    CItem item;
    item.Path = path;
    item.Size = text.size();
    item.PackSize = item.Size;
    item.IsVirtual = true;
    item.Data.assign(text.begin(), text.end());
    item.SourceBytes = sourceBytes;
    item.Crc = item.Data.empty() ? 0 : CrcCalc(item.Data.data(), item.Data.size());
    items.Add(item);
}

static void AddDirItem(CObjectVector<CItem> &items, const UString &path)
{
    CItem item;
    item.Path = path;
    item.IsDir = true;
    items.Add(item);
}

static void CopyByteRange(const std::vector<Byte> &file, UInt64 offset, size_t size, std::vector<Byte> &out)
{
    out.resize(size);
    if (size != 0)
        memcpy(out.data(), &file[(size_t)offset], size);
}

static void AddTextItemFromByteRange(CObjectVector<CItem> &items,
    const UString &path,
    const std::string &text,
    const std::vector<Byte> &file,
    UInt64 offset,
    size_t size)
{
    std::vector<Byte> sourceBytes;
    CopyByteRange(file, offset, size, sourceBytes);
    AddTextItem(items, path, text, sourceBytes);
}

static HRESULT GetItemBytes(const CObjectVector<CItem> &items,
    IInStream *stream,
    UInt64 phySize,
    UInt32 index,
    std::vector<Byte> &data)
{
    data.clear();
    if (index >= (UInt32)items.Size())
        return E_INVALIDARG;
    const CItem &item = items[(int)index];
    if (item.IsDir)
        return S_OK;
    if (item.IsVirtual)
    {
        data = item.Data;
        return S_OK;
    }
    if (!stream)
        return E_FAIL;
    if (item.Size > (UInt64)SIZE_MAX)
        return E_FAIL;
    if (item.Offset + item.Size > phySize)
        return E_FAIL;
    data.resize((size_t)item.Size);
    if (item.Size == 0)
        return S_OK;
    RINOK(SeekAbs(stream, item.Offset));
    return ReadExact(stream, data.data(), data.size());
}

static HRESULT GetItemSourceBytes(const CObjectVector<CItem> &items,
    IInStream *stream,
    UInt64 phySize,
    UInt32 index,
    std::vector<Byte> &data)
{
    data.clear();
    if (index >= (UInt32)items.Size())
        return E_INVALIDARG;
    const CItem &item = items[(int)index];
    if (item.IsDir)
        return S_OK;
    if (item.IsVirtual && !item.SourceBytes.empty())
    {
        data = item.SourceBytes;
        return S_OK;
    }
    return GetItemBytes(items, stream, phySize, index, data);
}

static bool ParseNamesChunk(const std::vector<Byte> &file, const CChunk &chunk, std::vector<UString> &names)
{
    names.clear();
    if (chunk.Size < 4)
        return false;
    UInt64 pos = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    const UInt32 count = ReadLE32(&file[(size_t)pos]);
    pos += 4;
    for (UInt32 i = 0; i < count; ++i)
    {
        std::string s;
        if (!ReadCStringAdv(file, pos, end, s))
            return false;
        names.push_back(PathFromAnsi(s, L"unnamed"));
    }
    return pos == end;
}

struct CUpdateEntry
{
    bool IsDir = false;
    std::string Path;
    std::vector<Byte> Data;
    std::vector<Byte> TemplateBytes;
};

static std::string ToLowerAscii(std::string s)
{
    for (size_t i = 0; i < s.size(); ++i)
    {
        char &c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
    }
    return s;
}

struct CLtxPair
{
    std::string Key;
    std::string Value;
};

struct CLtxSection
{
    std::string Name;
    std::vector<CLtxPair> Pairs;
};

struct CLtxDocument
{
    std::vector<CLtxSection> Sections;
};

static bool EqualsNoCaseAscii(const std::string &a, const char *b)
{
    const size_t n = strlen(b);
    if (a.size() != n)
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        char c1 = a[i];
        char c2 = b[i];
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + 32);
        if (c1 != c2)
            return false;
    }
    return true;
}

static bool IsAsciiSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static std::string TrimAscii(const std::string &s)
{
    size_t start = 0;
    while (start < s.size() && IsAsciiSpace(s[start]))
        ++start;
    size_t end = s.size();
    while (end > start && IsAsciiSpace(s[end - 1]))
        --end;
    return s.substr(start, end - start);
}

static std::string GetPathStemAscii(const std::string &path)
{
    size_t pos = path.find_last_of("\\/");
    std::string name = (pos == std::string::npos) ? path : path.substr(pos + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
        name.erase(dot);
    return name;
}

static std::string GetPathWithoutExtAscii(const std::string &path)
{
    const size_t slash = path.find_last_of("\\/");
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        return path.substr(0, dot);
    return path;
}

// Writers treat the visible archive path as the source of truth so renames persist
static std::string GetRelativePathWithoutExtAscii(const std::string &path, const char *prefix)
{
    size_t start = 0;
    if (prefix != NULL && prefix[0] != 0 && StartsWithNoCaseAscii(path, prefix))
        start = strlen(prefix);
    return GetPathWithoutExtAscii(path.substr(start));
}

// These are generated control views, so the XR formats cannot persist rename/delete for them
static bool IsSyntheticControlPathLower(const std::string &lowerPath)
{
    return lowerPath == "game_materials.ltx"
        || lowerPath == "particles.ltx"
        || lowerPath == "shaders_xrlc.ltx";
}

static void AppendCString(std::vector<Byte> &out, const std::string &value)
{
    out.insert(out.end(), value.begin(), value.end());
    out.push_back(0);
}

static void AppendFixedCString(std::vector<Byte> &out, const std::string &value, size_t width)
{
    if (width == 0)
        return;
    const size_t offset = out.size();
    out.insert(out.end(), width, 0);
    const size_t len = (std::min)(width, value.size());
    if (len != 0)
        memcpy(&out[offset], value.data(), len);
}

static void SetFixedCString(Byte *dst, size_t width, const std::string &value)
{
    if (width == 0)
        return;
    memset(dst, 0, width);
    const size_t len = (std::min)(width, value.size());
    if (len != 0)
        memcpy(dst, value.data(), len);
}

static bool ParseLtxDocument(const std::vector<Byte> &data, CLtxDocument &doc)
{
    doc.Sections.clear();
    std::string text((const char *)data.data(), data.size());
    CLtxSection *current = NULL;
    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string trimmed = TrimAscii(line);
        if (!trimmed.empty() && trimmed[0] != ';' && !(trimmed.size() >= 2 && trimmed[0] == '/' && trimmed[1] == '/'))
        {
            if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']')
            {
                CLtxSection section;
                section.Name = TrimAscii(trimmed.substr(1, trimmed.size() - 2));
                doc.Sections.push_back(section);
                current = &doc.Sections.back();
            }
            else
            {
                size_t eq = line.find('=');
                if (eq == std::string::npos)
                    return false;
                if (!current)
                {
                    CLtxSection section;
                    doc.Sections.push_back(section);
                    current = &doc.Sections.back();
                }
                CLtxPair pair;
                pair.Key = TrimAscii(line.substr(0, eq));
                pair.Value = line.substr(eq + 1);
                while (!pair.Value.empty() && (pair.Value[0] == ' ' || pair.Value[0] == '\t'))
                    pair.Value.erase(pair.Value.begin());
                if (pair.Key.empty())
                    return false;
                current->Pairs.push_back(pair);
            }
        }
        if (end == text.size())
            break;
        pos = end + 1;
    }
    return true;
}

static const CLtxSection *FindSectionNoCase(const CLtxDocument &doc, const char *name)
{
    for (size_t i = 0; i < doc.Sections.size(); ++i)
        if (EqualsNoCaseAscii(doc.Sections[i].Name, name))
            return &doc.Sections[i];
    return NULL;
}

static const std::string *FindFirstValueNoCase(const CLtxSection *section, const char *key)
{
    if (!section)
        return NULL;
    for (size_t i = 0; i < section->Pairs.size(); ++i)
        if (EqualsNoCaseAscii(section->Pairs[i].Key, key))
            return &section->Pairs[i].Value;
    return NULL;
}

static const std::string *FindNextValueNoCase(const CLtxSection *section, const char *key, size_t &index)
{
    if (!section)
        return NULL;
    for (size_t i = index; i < section->Pairs.size(); ++i)
    {
        if (EqualsNoCaseAscii(section->Pairs[i].Key, key))
        {
            index = i + 1;
            return &section->Pairs[i].Value;
        }
    }
    return NULL;
}

static bool TryGetValueNoCase(const CLtxDocument &doc, const char *section, const char *key, std::string &value)
{
    const CLtxSection *sec = FindSectionNoCase(doc, section);
    const std::string *val = FindFirstValueNoCase(sec, key);
    if (!val)
        return false;
    value = *val;
    return true;
}

static void SplitCsvTokens(const std::string &text, std::vector<std::string> &tokens)
{
    tokens.clear();
    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t end = text.find(',', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string token = TrimAscii(text.substr(pos, end - pos));
        if (!token.empty())
            tokens.push_back(token);
        if (end == text.size())
            break;
        pos = end + 1;
    }
}

static bool TryParseUInt32Text(const std::string &text, UInt32 &value)
{
    const std::string trimmed = TrimAscii(text);
    if (trimmed.empty())
        return false;
    char *end = NULL;
    const unsigned long long parsed = strtoull(trimmed.c_str(), &end, 0);
    if (end == trimmed.c_str() || *end != '\0' || parsed > 0xFFFFFFFFULL)
        return false;
    value = (UInt32)parsed;
    return true;
}

static bool TryParseUInt16Text(const std::string &text, UInt16 &value)
{
    UInt32 tmp = 0;
    if (!TryParseUInt32Text(text, tmp) || tmp > 0xFFFF)
        return false;
    value = (UInt16)tmp;
    return true;
}

static bool TryParseFloatText(const std::string &text, float &value)
{
    const std::string trimmed = TrimAscii(text);
    if (trimmed.empty())
        return false;
    char *end = NULL;
    value = strtof(trimmed.c_str(), &end);
    return end != trimmed.c_str() && *end == '\0';
}

static bool TryParseUInt32Csv(const std::string &text, size_t minCount, size_t maxCount, UInt32 *values, size_t &count)
{
    std::vector<std::string> tokens;
    SplitCsvTokens(text, tokens);
    if (tokens.size() < minCount || tokens.size() > maxCount)
        return false;
    for (size_t i = 0; i < tokens.size(); ++i)
        if (!TryParseUInt32Text(tokens[i], values[i]))
            return false;
    count = tokens.size();
    return true;
}

static bool TryParseFloatCsv(const std::string &text, size_t minCount, size_t maxCount, float *values, size_t &count)
{
    std::vector<std::string> tokens;
    SplitCsvTokens(text, tokens);
    if (tokens.size() < minCount || tokens.size() > maxCount)
        return false;
    for (size_t i = 0; i < tokens.size(); ++i)
        if (!TryParseFloatText(tokens[i], values[i]))
            return false;
    count = tokens.size();
    return true;
}

struct CNamedFlag
{
    const char *Name;
    UInt32 Mask;
};

static bool ParseNamedFlagsCsv(const std::string &text, const CNamedFlag *flags, size_t numFlags, UInt32 &value)
{
    value = 0;
    std::vector<std::string> tokens;
    SplitCsvTokens(text, tokens);
    for (size_t i = 0; i < tokens.size(); ++i)
    {
        bool matched = false;
        for (size_t j = 0; j < numFlags; ++j)
        {
            if (EqualsNoCaseAscii(tokens[i], flags[j].Name))
            {
                value |= flags[j].Mask;
                matched = true;
                break;
            }
        }
        if (matched)
            continue;
        UInt32 numeric = 0;
        if (!TryParseUInt32Text(tokens[i], numeric))
            return false;
        value |= numeric;
    }
    return true;
}

static bool TryGetIndexedValue(const CLtxSection *section, size_t index, const char *name, std::string &value)
{
    if (!section)
        return false;
    const std::string key = std::to_string((unsigned long long)index) + ":" + name;
    const std::string *found = FindFirstValueNoCase(section, key.c_str());
    if (!found)
        return false;
    value = *found;
    return true;
}

static bool BuildShadersFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool BuildShadersXrlcFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool BuildLanimsFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool BuildSoundEnvironmentFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool BuildGameMtlFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool BuildParticlesFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out);

static bool ParseShaderConstantsLtx(const std::vector<Byte> &file, const CChunk &chunk, CObjectVector<CItem> &items)
{
    UInt64 pos = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    while (pos < end)
    {
        const UInt64 recordStart = pos;
        std::string nameA;
        if (!ReadCStringAdv(file, pos, end, nameA))
            return false;
        if (end - pos < 80)
            return false;
        UInt32 fn[4];
        float args[4][4];
        for (unsigned i = 0; i < 4; ++i)
        {
            fn[i] = ReadLE32(&file[(size_t)pos]);
            pos += 4;
            for (unsigned j = 0; j < 4; ++j)
            {
                args[i][j] = ReadLEFloat(&file[(size_t)pos]);
                pos += 4;
            }
        }
        std::string text;
        text += "[general]\n";
        text += "name = "; text += nameA; text += "\n\n";
        static const char *kChannel[4] = { "_R", "_G", "_B", "_A" };
        for (unsigned i = 0; i < 4; ++i)
        {
            text += "["; text += kChannel[i]; text += "]\n";
            text += "type = "; text += std::to_string(fn[i]); text += "\n";
            text += "args = ";
            text += FormatFloat(args[i][0]); text += ",";
            text += FormatFloat(args[i][1]); text += ",";
            text += FormatFloat(args[i][2]); text += "\n";
            if (i + 1 < 4)
                text += "\n";
        }
        UString nameW = PathFromAnsi(nameA, L"constant");
        NormalizePath(nameW);
        UString path = L"CONSTANTS\\";
        path += nameW;
        path += L".ltx";
        AddTextItemFromByteRange(items, path, text, file, recordStart, (size_t)(pos - recordStart));
    }
    return pos == end;
}

static bool ParseShaderMatricesLtx(const std::vector<Byte> &file, const CChunk &chunk, CObjectVector<CItem> &items)
{
    UInt64 pos = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    while (pos < end)
    {
        const UInt64 recordStart = pos;
        std::string nameA;
        if (!ReadCStringAdv(file, pos, end, nameA))
            return false;
        if (end - pos < 108)
            return false;
        const UInt32 dwMode = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        const UInt32 tcm = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        UInt32 fn[5];
        float args[5][4];
        for (unsigned i = 0; i < 5; ++i)
        {
            fn[i] = ReadLE32(&file[(size_t)pos]);
            pos += 4;
            for (unsigned j = 0; j < 4; ++j)
            {
                args[i][j] = ReadLEFloat(&file[(size_t)pos]);
                pos += 4;
            }
        }
        std::string text;
        text += "[general]\n";
        text += "name = "; text += nameA; text += "\n";
        text += "dwmode = "; text += std::to_string(dwMode); text += "\n";
        text += "tcm = "; text += std::to_string(tcm); text += "\n\n";
        static const char *kWaveName[5] = { "scaleU", "scaleV", "rotate", "scrollU", "scrollV" };
        for (unsigned i = 0; i < 5; ++i)
        {
            text += "["; text += kWaveName[i]; text += "]\n";
            text += "type = "; text += std::to_string(fn[i]); text += "\n";
            text += "args = ";
            text += FormatFloat(args[i][0]); text += ",";
            text += FormatFloat(args[i][1]); text += ",";
            text += FormatFloat(args[i][2]); text += "\n";
            if (i + 1 < 5)
                text += "\n";
        }
        UString nameW = PathFromAnsi(nameA, L"matrix");
        NormalizePath(nameW);
        UString path = L"MATRICES\\";
        path += nameW;
        path += L".ltx";
        AddTextItemFromByteRange(items, path, text, file, recordStart, (size_t)(pos - recordStart));
    }
    return pos == end;
}

struct CBlenderSetEntry
{
    UInt32 Id = 0;
    std::string Name;
};

struct CBlenderProperty
{
    UInt32 Type = 0;
    std::string Name;
    std::string StringValue;
    UInt32 IntValues[3] = { 0, 0, 0 };
    UInt32 BoolValue = 0;
    UInt32 TokenValues[2] = { 0, 0 };
    std::vector<CBlenderSetEntry> Sets;
};

enum
{
    kBlenderPidMarker = 0,
    kBlenderPidMatrix = 1,
    kBlenderPidConstant = 2,
    kBlenderPidTexture = 3,
    kBlenderPidInteger = 4,
    kBlenderPidBool = 6,
    kBlenderPidToken = 7
};

enum class EBlenderTextSection
{
    General,
    BaseTexture,
    Properties
};

static bool ParseBlenderProperty(const std::vector<Byte> &file, UInt64 &pos, UInt64 end, CBlenderProperty &prop)
{
    prop = CBlenderProperty();
    if (end - pos < 4)
        return false;
    prop.Type = ReadLE32(&file[(size_t)pos]);
    pos += 4;
    if (!ReadCStringAdv(file, pos, end, prop.Name))
        return false;
    switch (prop.Type)
    {
        case kBlenderPidMarker:
            return true;
        case kBlenderPidMatrix:
        case kBlenderPidConstant:
        case kBlenderPidTexture:
            if (end - pos < 64)
                return false;
            prop.StringValue = ReadFixedCString(file, pos, 64);
            pos += 64;
            return true;
        case kBlenderPidInteger:
            if (end - pos < 12)
                return false;
            prop.IntValues[0] = ReadLE32(&file[(size_t)pos]);
            prop.IntValues[1] = ReadLE32(&file[(size_t)pos + 4]);
            prop.IntValues[2] = ReadLE32(&file[(size_t)pos + 8]);
            pos += 12;
            return true;
        case kBlenderPidBool:
            if (end - pos < 4)
                return false;
            prop.BoolValue = ReadLE32(&file[(size_t)pos]);
            pos += 4;
            return true;
        case kBlenderPidToken:
        {
            if (end - pos < 8)
                return false;
            prop.TokenValues[0] = ReadLE32(&file[(size_t)pos]);
            prop.TokenValues[1] = ReadLE32(&file[(size_t)pos + 4]);
            pos += 8;
            const UInt32 setCount = prop.TokenValues[1];
            if ((UInt64)setCount > (end - pos) / 68ULL)
                return false;
            for (UInt32 i = 0; i < setCount; ++i)
            {
                CBlenderSetEntry set;
                set.Id = ReadLE32(&file[(size_t)pos]);
                pos += 4;
                set.Name = ReadFixedCString(file, pos, 64);
                pos += 64;
                prop.Sets.push_back(set);
            }
            return true;
        }
        default:
            return false;
    }
}

static std::string BlenderPropertyValueToText(const CBlenderProperty &prop)
{
    switch (prop.Type)
    {
        case kBlenderPidMatrix:
        case kBlenderPidConstant:
        case kBlenderPidTexture:
            return prop.StringValue;
        case kBlenderPidInteger:
        {
            std::string value;
            value += std::to_string(prop.IntValues[0]);
            value += ",";
            value += std::to_string(prop.IntValues[1]);
            value += ",";
            value += std::to_string(prop.IntValues[2]);
            return value;
        }
        case kBlenderPidBool:
            return std::to_string(prop.BoolValue);
        case kBlenderPidToken:
        {
            std::string value;
            value += std::to_string(prop.TokenValues[0]);
            value += ",";
            value += std::to_string(prop.TokenValues[1]);
            return value;
        }
        default:
            return std::string();
    }
}

static void AppendBlenderSection(std::string &text, const char *section, const std::vector<std::string> &lines)
{
    if (lines.empty())
        return;
    text += "\n[";
    text += section;
    text += "]\n";
    for (size_t i = 0; i < lines.size(); ++i)
    {
        text += lines[i];
        text += "\n";
    }
}

static bool ParseBlenderLtxText(const std::vector<Byte> &file, const CChunk &chunk, std::string &text)
{
    text.clear();
    const UInt64 start = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    if (start > (UInt64)file.size() || chunk.Size > (UInt64)file.size() - start)
        return false;
    if (chunk.Size < 176)
        return false;
    std::string cls = ReadFixedCString(file, start, 8);
    std::reverse(cls.begin(), cls.end());
    std::string blenderName;
    {
        UInt64 pos = start + 8;
        const UInt64 nameEnd = std::min<UInt64>(start + 136, end);
        if (pos < nameEnd)
            (void)ReadCStringAdv(file, pos, nameEnd, blenderName);
    }
    std::string computer;
    {
        UInt64 pos = start + 136;
        const UInt64 computerEnd = std::min<UInt64>(start + 168, end);
        if (pos < computerEnd)
            (void)ReadCStringAdv(file, pos, computerEnd, computer);
    }
    const UInt32 ctime = ReadLE32(&file[(size_t)(start + 168)]);
    const UInt16 version = ReadLE16(&file[(size_t)(start + 172)]);
    std::vector<CBlenderProperty> props;
    UInt64 pos = start + 176;
    while (pos < end)
    {
        CBlenderProperty prop;
        if (!ParseBlenderProperty(file, pos, end, prop))
            return false;
        props.push_back(prop);
    }
    std::vector<std::string> generalLines;
    std::vector<std::string> baseTextureLines;
    std::vector<std::string> propertyLines;
    std::vector<std::string> setLines;
    bool hasSetSection = false;
    EBlenderTextSection section = EBlenderTextSection::Properties;
    unsigned baseTextureValueCount = 0;
    for (size_t i = 0; i < props.size(); ++i)
    {
        const CBlenderProperty &prop = props[i];
        if (prop.Type == kBlenderPidMarker)
        {
            if (prop.Name == "General")
            {
                section = EBlenderTextSection::General;
            }
            else if (prop.Name == "Base Texture")
            {
                section = EBlenderTextSection::BaseTexture;
            }
            else
            {
                section = EBlenderTextSection::Properties;
                if (!prop.Name.empty())
                {
                    std::string line = "class = ";
                    line += prop.Name;
                    propertyLines.push_back(line);
                }
            }
            continue;
        }
        std::string line = prop.Name;
        line += " = ";
        line += BlenderPropertyValueToText(prop);
        switch (section)
        {
            case EBlenderTextSection::General:
                generalLines.push_back(line);
                break;
            case EBlenderTextSection::BaseTexture:
                if (baseTextureValueCount < 2)
                {
                    baseTextureLines.push_back(line);
                    ++baseTextureValueCount;
                }
                else
                {
                    section = EBlenderTextSection::Properties;
                    propertyLines.push_back(line);
                }
                break;
            case EBlenderTextSection::Properties:
                propertyLines.push_back(line);
                break;
        }
        if (prop.Type == kBlenderPidToken)
            hasSetSection = true;
        for (size_t s = 0; s < prop.Sets.size(); ++s)
        {
            std::string setLine = std::to_string(prop.Sets[s].Id);
            setLine += " = ";
            setLine += prop.Sets[s].Name;
            setLines.push_back(setLine);
        }
    }
    if (cls == "MODEL   ")
    {
        int alphaRefIndex = -1;
        int useAlphaIndex = -1;
        for (size_t i = 0; i < propertyLines.size(); ++i)
        {
            if (propertyLines[i].compare(0, 12, "Alpha ref = ") == 0)
                alphaRefIndex = (int)i;
            else if (propertyLines[i].compare(0, 20, "Use alpha-channel = ") == 0)
                useAlphaIndex = (int)i;
        }
        if (alphaRefIndex >= 0 && useAlphaIndex >= 0 && useAlphaIndex < alphaRefIndex)
            std::swap(propertyLines[(size_t)alphaRefIndex], propertyLines[(size_t)useAlphaIndex]);
    }
    text += "[common]\n";
    text += "cls = ";
    text += cls;
    text += "\n";
    text += "name = ";
    text += blenderName;
    text += "\n";
    text += "computer = ";
    text += computer;
    text += "\n";
    text += "ctime = ";
    text += std::to_string(ctime);
    text += "\n";
    text += "version = ";
    text += std::to_string(version);
    text += "\n";
    AppendBlenderSection(text, "General", generalLines);
    AppendBlenderSection(text, "Base Texture", baseTextureLines);
    text += "\n[properties]\n";
    for (size_t i = 0; i < propertyLines.size(); ++i)
    {
        text += propertyLines[i];
        text += "\n";
    }
    if (hasSetSection)
    {
        text += "\n[sets]\n";
        for (size_t i = 0; i < setLines.size(); ++i)
        {
            text += setLines[i];
            text += "\n";
        }
    }
    return true;
}

static bool ParseShaders(const std::vector<Byte> &file,
    const std::vector<CChunk> &top,
    bool binMode,
    CObjectVector<CItem> &items)
{
    const CChunk *constants = FindChunkById(top, 0);
    const CChunk *matrices = FindChunkById(top, 1);
    const CChunk *blenders = FindChunkById(top, 2);
    const CChunk *namesChunk = FindChunkById(top, 3);
    if (!blenders)
        return false;
    std::vector<UString> names;
    if (namesChunk && !ParseNamesChunk(file, *namesChunk, names))
        return false;
    std::vector<CChunk> blenderChunks;
    if (!ParseChunks(file, blenders->DataOffset, blenders->Size, blenderChunks))
        return false;
    if (binMode)
    {
        if (constants)
            AddRawItem(items, file, L"CONSTANTS.bin", constants->DataOffset, constants->Size);
        if (matrices)
            AddRawItem(items, file, L"MATRICES.bin", matrices->DataOffset, matrices->Size);
        for (size_t i = 0; i < blenderChunks.size(); ++i)
        {
            UString name;
            if (i < names.size())
                name = names[i];
            else
                name = PathFromAnsi(ReadFixedCString(file, blenderChunks[i].DataOffset + 8, 128), L"unnamed");
            NormalizePath(name);
            if (name.IsEmpty())
                name = MakeIndexedName(L"unnamed_", i);
            UString path = L"BLENDERS\\";
            path += name;
            path += L".bin";
            AddRawItem(items, file, path, blenderChunks[i].DataOffset, blenderChunks[i].Size);
        }
        return true;
    }
    if (constants)
    {
        const size_t before = items.Size();
        if (!ParseShaderConstantsLtx(file, *constants, items))
            return false;
        if (items.Size() == before)
            AddDirItem(items, L"CONSTANTS");
    }
    if (matrices)
    {
        const size_t before = items.Size();
        if (!ParseShaderMatricesLtx(file, *matrices, items))
            return false;
        if (items.Size() == before)
            AddDirItem(items, L"MATRICES");
    }
    for (size_t i = 0; i < blenderChunks.size(); ++i)
    {
        UString name;
        if (i < names.size())
            name = names[i];
        else
            name = PathFromAnsi(ReadFixedCString(file, blenderChunks[i].DataOffset + 8, 128), L"unnamed");
        NormalizePath(name);
        if (name.IsEmpty())
            name = MakeIndexedName(L"unnamed_", i);
        std::string text;
        if (!ParseBlenderLtxText(file, blenderChunks[i], text))
        {
            // Unknown blender layout: keep archive readable with a minimal fallback.
            std::string cls = ReadFixedCString(file, blenderChunks[i].DataOffset, 8);
            std::reverse(cls.begin(), cls.end());
            text += "[common]\n";
            text += "cls = ";
            text += cls;
            text += "\n";
            text += "size = ";
            text += std::to_string(blenderChunks[i].Size);
            text += "\n";
        }
        UString path = L"BLENDERS\\";
        path += name;
        path += L".ltx";
        AddTextItemFromByteRange(items, path, text, file, blenderChunks[i].DataOffset, blenderChunks[i].Size);
    }
    if (blenderChunks.empty())
        AddDirItem(items, L"BLENDERS");
    return true;
}

static bool TryParseShaderConstantTemplate(const std::vector<Byte> &data,
    std::string &name,
    UInt32 fn[4],
    float args[4][4])
{
    UInt64 pos = 0;
    const UInt64 end = data.size();
    if (!ReadCStringAdv(data, pos, end, name) || end - pos < 80)
        return false;
    for (unsigned i = 0; i < 4; ++i)
    {
        fn[i] = ReadLE32(&data[(size_t)pos]);
        pos += 4;
        for (unsigned j = 0; j < 4; ++j)
        {
            args[i][j] = ReadLEFloat(&data[(size_t)pos]);
            pos += 4;
        }
    }
    return pos == end;
}

static bool BuildShaderConstantEntryFromLtx(const CUpdateEntry &file, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    const CLtxSection *general = FindSectionNoCase(doc, "general");
    const bool hasTemplate = !file.TemplateBytes.empty();
    std::string name = GetRelativePathWithoutExtAscii(file.Path, "CONSTANTS\\");
    UInt32 fn[4] = { 0, 0, 0, 0 };
    float args[4][4] = {};
    if (hasTemplate && !TryParseShaderConstantTemplate(file.TemplateBytes, name, fn, args))
        return false;
    // The template seeds values, but the current path still owns the stored logical name
    name = GetRelativePathWithoutExtAscii(file.Path, "CONSTANTS\\");
    if (general)
    {
        const std::string *value = FindFirstValueNoCase(general, "name");
        (void)value;
    }
    static const char *kSections[4] = { "_R", "_G", "_B", "_A" };
    for (unsigned i = 0; i < 4; ++i)
    {
        const CLtxSection *section = FindSectionNoCase(doc, kSections[i]);
        if (!section)
        {
            if (!hasTemplate)
                return false;
            continue;
        }
        const std::string *typeText = FindFirstValueNoCase(section, "type");
        if (typeText)
        {
            if (!TryParseUInt32Text(*typeText, fn[i]))
                return false;
        }
        else if (!hasTemplate)
        {
            return false;
        }
        const std::string *argsText = FindFirstValueNoCase(section, "args");
        if (argsText)
        {
            size_t count = 0;
            float parsed[4] = { args[i][0], args[i][1], args[i][2], args[i][3] };
            if (!TryParseFloatCsv(*argsText, 3, 4, parsed, count))
                return false;
            args[i][0] = parsed[0];
            args[i][1] = parsed[1];
            args[i][2] = parsed[2];
            if (count > 3)
                args[i][3] = parsed[3];
        }
        else if (!hasTemplate)
        {
            return false;
        }
    }
    out.clear();
    AppendCString(out, name);
    for (unsigned i = 0; i < 4; ++i)
    {
        WriteLE32(out, fn[i]);
        for (unsigned j = 0; j < 4; ++j)
            WriteLEFloat(out, args[i][j]);
    }
    return true;
}

static bool TryParseShaderMatrixTemplate(const std::vector<Byte> &data,
    std::string &name,
    UInt32 &dwMode,
    UInt32 &tcm,
    UInt32 fn[5],
    float args[5][4])
{
    UInt64 pos = 0;
    const UInt64 end = data.size();
    if (!ReadCStringAdv(data, pos, end, name) || end - pos < 108)
        return false;
    dwMode = ReadLE32(&data[(size_t)pos]);
    pos += 4;
    tcm = ReadLE32(&data[(size_t)pos]);
    pos += 4;
    for (unsigned i = 0; i < 5; ++i)
    {
        fn[i] = ReadLE32(&data[(size_t)pos]);
        pos += 4;
        for (unsigned j = 0; j < 4; ++j)
        {
            args[i][j] = ReadLEFloat(&data[(size_t)pos]);
            pos += 4;
        }
    }
    return pos == end;
}

static bool BuildShaderMatrixEntryFromLtx(const CUpdateEntry &file, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    const CLtxSection *general = FindSectionNoCase(doc, "general");
    const bool hasTemplate = !file.TemplateBytes.empty();
    std::string name = GetRelativePathWithoutExtAscii(file.Path, "MATRICES\\");
    UInt32 dwMode = 0;
    UInt32 tcm = 0;
    UInt32 fn[5] = { 0, 0, 0, 0, 0 };
    float args[5][4] = {};
    if (hasTemplate && !TryParseShaderMatrixTemplate(file.TemplateBytes, name, dwMode, tcm, fn, args))
        return false;
    // Keep matrix record names aligned with the renamed path as well
    name = GetRelativePathWithoutExtAscii(file.Path, "MATRICES\\");
    if (general)
    {
        const std::string *value = FindFirstValueNoCase(general, "name");
        (void)value;
        value = FindFirstValueNoCase(general, "dwmode");
        if (value)
        {
            if (!TryParseUInt32Text(*value, dwMode))
                return false;
        }
        else if (!hasTemplate)
        {
            return false;
        }
        value = FindFirstValueNoCase(general, "tcm");
        if (value)
        {
            if (!TryParseUInt32Text(*value, tcm))
                return false;
        }
        else if (!hasTemplate)
        {
            return false;
        }
    }
    else if (!hasTemplate)
    {
        return false;
    }
    static const char *kSections[5] = { "scaleU", "scaleV", "rotate", "scrollU", "scrollV" };
    for (unsigned i = 0; i < 5; ++i)
    {
        const CLtxSection *section = FindSectionNoCase(doc, kSections[i]);
        if (!section)
        {
            if (!hasTemplate)
                return false;
            continue;
        }
        const std::string *typeText = FindFirstValueNoCase(section, "type");
        if (typeText)
        {
            if (!TryParseUInt32Text(*typeText, fn[i]))
                return false;
        }
        else if (!hasTemplate)
        {
            return false;
        }
        const std::string *argsText = FindFirstValueNoCase(section, "args");
        if (argsText)
        {
            size_t count = 0;
            float parsed[4] = { args[i][0], args[i][1], args[i][2], args[i][3] };
            if (!TryParseFloatCsv(*argsText, 3, 4, parsed, count))
                return false;
            args[i][0] = parsed[0];
            args[i][1] = parsed[1];
            args[i][2] = parsed[2];
            if (count > 3)
                args[i][3] = parsed[3];
        }
        else if (!hasTemplate)
        {
            return false;
        }
    }
    out.clear();
    AppendCString(out, name);
    WriteLE32(out, dwMode);
    WriteLE32(out, tcm);
    for (unsigned i = 0; i < 5; ++i)
    {
        WriteLE32(out, fn[i]);
        for (unsigned j = 0; j < 4; ++j)
            WriteLEFloat(out, args[i][j]);
    }
    return true;
}

static bool TryParseBlenderTemplate(const std::vector<Byte> &data,
    std::string &cls,
    std::string &blenderName,
    std::string &computer,
    UInt32 &ctime,
    UInt16 &version,
    std::vector<CBlenderProperty> &props)
{
    cls.clear();
    blenderName.clear();
    computer.clear();
    props.clear();
    if (data.size() < 176)
        return false;
    cls = ReadFixedCString(data, 0, 8);
    std::reverse(cls.begin(), cls.end());
    {
        UInt64 pos = 8;
        const UInt64 end = 136;
        if (pos < end)
            (void)ReadCStringAdv(data, pos, end, blenderName);
    }
    {
        UInt64 pos = 136;
        const UInt64 end = 168;
        if (pos < end)
            (void)ReadCStringAdv(data, pos, end, computer);
    }
    ctime = ReadLE32(&data[168]);
    version = ReadLE16(&data[172]);
    UInt64 pos = 176;
    const UInt64 end = data.size();
    while (pos < end)
    {
        CBlenderProperty prop;
        if (!ParseBlenderProperty(data, pos, end, prop))
            return false;
        props.push_back(prop);
    }
    return true;
}

static bool BuildBlenderPropertyBytes(const CBlenderProperty &prop, std::vector<Byte> &out)
{
    WriteLE32(out, prop.Type);
    AppendCString(out, prop.Name);
    switch (prop.Type)
    {
        case kBlenderPidMarker:
            return true;
        case kBlenderPidMatrix:
        case kBlenderPidConstant:
        case kBlenderPidTexture:
            AppendFixedCString(out, prop.StringValue, 64);
            return true;
        case kBlenderPidInteger:
            WriteLE32(out, prop.IntValues[0]);
            WriteLE32(out, prop.IntValues[1]);
            WriteLE32(out, prop.IntValues[2]);
            return true;
        case kBlenderPidBool:
            WriteLE32(out, prop.BoolValue);
            return true;
        case kBlenderPidToken:
            WriteLE32(out, prop.TokenValues[0]);
            WriteLE32(out, (UInt32)prop.Sets.size());
            for (size_t i = 0; i < prop.Sets.size(); ++i)
            {
                WriteLE32(out, prop.Sets[i].Id);
                AppendFixedCString(out, prop.Sets[i].Name, 64);
            }
            return true;
        default:
            return false;
    }
}

static UInt32 InferBlenderPropertyType(const std::string &name, const std::string &value)
{
    const std::string lowerName = ToLowerAscii(name);
    if (lowerName.find("transform") != std::string::npos || lowerName.find("xform") != std::string::npos)
        return kBlenderPidMatrix;
    if (lowerName.find("factor") != std::string::npos || lowerName.find("constant") != std::string::npos)
        return kBlenderPidConstant;
    UInt32 ints[3] = { 0, 0, 0 };
    size_t count = 0;
    if (TryParseUInt32Csv(value, 3, 3, ints, count))
        return kBlenderPidInteger;
    if (TryParseUInt32Csv(value, 2, 2, ints, count))
        return kBlenderPidToken;
    if (TryParseUInt32Csv(value, 1, 1, ints, count) && (ints[0] == 0 || ints[0] == 1))
        return kBlenderPidBool;
    return kBlenderPidTexture;
}

static bool ApplyBlenderValue(const std::string &value, UInt32 type, CBlenderProperty &prop)
{
    switch (type)
    {
        case kBlenderPidMatrix:
        case kBlenderPidConstant:
        case kBlenderPidTexture:
            prop.StringValue = value;
            return true;
        case kBlenderPidInteger:
        {
            size_t count = 0;
            if (!TryParseUInt32Csv(value, 3, 3, prop.IntValues, count))
                return false;
            return true;
        }
        case kBlenderPidBool:
            return TryParseUInt32Text(value, prop.BoolValue);
        case kBlenderPidToken:
        {
            size_t count = 0;
            if (!TryParseUInt32Csv(value, 2, 2, prop.TokenValues, count))
                return false;
            return true;
        }
        default:
            return false;
    }
}

static bool BuildBlenderBytes(const std::string &cls,
    const std::string &blenderName,
    const std::string &computer,
    UInt32 ctime,
    UInt16 version,
    const std::vector<CBlenderProperty> &props,
    std::vector<Byte> &out)
{
    out.clear();
    std::string storedCls = cls;
    if (storedCls.size() > 8)
        storedCls.erase(8);
    std::reverse(storedCls.begin(), storedCls.end());
    AppendFixedCString(out, storedCls, 8);
    AppendFixedCString(out, blenderName, 128);
    AppendFixedCString(out, computer, 32);
    WriteLE32(out, ctime);
    WriteLE16(out, version);
    WriteLE16(out, 0);
    for (size_t i = 0; i < props.size(); ++i)
        if (!BuildBlenderPropertyBytes(props[i], out))
            return false;
    return true;
}

static void ReorderNewBlenderProps(const std::string &cls, std::vector<CBlenderProperty> &props)
{
    // stkutils exports some classes in a user-friendly order that does not match
    // the binary write order. New archives do not have template bytes, so we need
    // to restore the canonical serialization order here.
    const char *const *order = NULL;
    size_t orderCount = 0;
    static const char *const kModelOrder[] =
    {
        "General",
        "Priority",
        "Strict sorting",
        "Base Texture",
        "Name",
        "Transform",
        "Use alpha-channel",
        "Alpha ref",
        "Tessellation"
    };
    if (cls == "MODEL   ")
    {
        order = kModelOrder;
        orderCount = Z7_ARRAY_SIZE(kModelOrder);
    }
    if (!order)
        return;

    std::vector<CBlenderProperty> reordered;
    reordered.reserve(props.size());
    std::vector<bool> used(props.size(), false);
    for (size_t i = 0; i < orderCount; ++i)
    {
        for (size_t j = 0; j < props.size(); ++j)
        {
            if (used[j] || !EqualsNoCaseAscii(props[j].Name, order[i]))
                continue;
            reordered.push_back(props[j]);
            used[j] = true;
            break;
        }
    }
    for (size_t i = 0; i < props.size(); ++i)
    {
        if (!used[i])
            reordered.push_back(props[i]);
    }
    props.swap(reordered);
}

static bool BuildBlenderEntryFromLtx(const CUpdateEntry &file, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    const CLtxSection *common = FindSectionNoCase(doc, "common");
    const CLtxSection *general = FindSectionNoCase(doc, "General");
    const CLtxSection *baseTexture = FindSectionNoCase(doc, "Base Texture");
    const CLtxSection *properties = FindSectionNoCase(doc, "properties");
    const CLtxSection *setsSection = FindSectionNoCase(doc, "sets");
    std::vector<CBlenderSetEntry> orderedSets;
    if (setsSection)
    {
        for (size_t i = 0; i < setsSection->Pairs.size(); ++i)
        {
            UInt32 id = 0;
            if (!TryParseUInt32Text(setsSection->Pairs[i].Key, id))
                return false;
            CBlenderSetEntry set;
            set.Id = id;
            set.Name = setsSection->Pairs[i].Value;
            orderedSets.push_back(set);
        }
    }
    std::string cls = "UNKNOWN";
    std::string blenderName = GetRelativePathWithoutExtAscii(file.Path, "BLENDERS\\");
    if (blenderName.empty())
        blenderName = GetPathStemAscii(file.Path);
    std::string computer;
    UInt32 ctime = 0;
    UInt16 version = 0;
    std::vector<CBlenderProperty> props;
    if (!file.TemplateBytes.empty())
    {
        if (!TryParseBlenderTemplate(file.TemplateBytes, cls, blenderName, computer, ctime, version, props))
            return false;
        if (common)
        {
            const std::string *value = FindFirstValueNoCase(common, "cls");
            if (value)
                cls = *value;
            value = FindFirstValueNoCase(common, "computer");
            if (value)
                computer = *value;
            value = FindFirstValueNoCase(common, "ctime");
            if (value && !TryParseUInt32Text(*value, ctime))
                return false;
            value = FindFirstValueNoCase(common, "version");
            if (value && !TryParseUInt16Text(*value, version))
                return false;
        }
        // The archive path is the authoritative blender identity so archive renames persist.
        blenderName = GetRelativePathWithoutExtAscii(file.Path, "BLENDERS\\");
        if (blenderName.empty())
            blenderName = GetPathStemAscii(file.Path);
        EBlenderTextSection section = EBlenderTextSection::Properties;
        unsigned baseTextureValueCount = 0;
        size_t classPos = 0;
        size_t setPos = 0;
        for (size_t i = 0; i < props.size(); ++i)
        {
            CBlenderProperty &prop = props[i];
            if (prop.Type == kBlenderPidMarker)
            {
                if (EqualsNoCaseAscii(prop.Name, "General"))
                {
                    section = EBlenderTextSection::General;
                    baseTextureValueCount = 0;
                }
                else if (EqualsNoCaseAscii(prop.Name, "Base Texture"))
                {
                    section = EBlenderTextSection::BaseTexture;
                    baseTextureValueCount = 0;
                }
                else
                {
                    section = EBlenderTextSection::Properties;
                    const std::string *value = FindNextValueNoCase(properties, "class", classPos);
                    if (value)
                        prop.Name = *value;
                }
                continue;
            }
            const CLtxSection *source = properties;
            if (section == EBlenderTextSection::General)
            {
                source = general;
            }
            else if (section == EBlenderTextSection::BaseTexture)
            {
                // Only the first two values after the Base Texture marker belong to that section.
                if (baseTextureValueCount < 2)
                {
                    source = baseTexture;
                    ++baseTextureValueCount;
                }
                else
                {
                    section = EBlenderTextSection::Properties;
                }
            }
            const std::string *value = FindFirstValueNoCase(source, prop.Name.c_str());
            if (value && !ApplyBlenderValue(*value, prop.Type, prop))
                return false;
            if (prop.Type == kBlenderPidToken)
            {
                const UInt32 desired = prop.TokenValues[1];
                const std::vector<CBlenderSetEntry> fallbackSets = prop.Sets;
                std::vector<CBlenderSetEntry> newSets;
                newSets.reserve(desired);
                for (UInt32 s = 0; s < desired; ++s)
                {
                    if (setPos < orderedSets.size())
                        newSets.push_back(orderedSets[setPos++]);
                    else if (s < fallbackSets.size())
                        newSets.push_back(fallbackSets[s]);
                }
                prop.Sets.swap(newSets);
                prop.TokenValues[1] = (UInt32)prop.Sets.size();
            }
        }
        return BuildBlenderBytes(cls, blenderName, computer, ctime, version, props, out);
    }
    if (common)
    {
        const std::string *value = FindFirstValueNoCase(common, "cls");
        if (value)
            cls = *value;
        value = FindFirstValueNoCase(common, "computer");
        if (value)
            computer = *value;
        value = FindFirstValueNoCase(common, "ctime");
        if (value && !TryParseUInt32Text(*value, ctime))
            return false;
        value = FindFirstValueNoCase(common, "version");
        if (value && !TryParseUInt16Text(*value, version))
            return false;
    }
    size_t setPos = 0;
    auto appendProp = [&](const CLtxPair &pair) -> bool
    {
        CBlenderProperty prop;
        prop.Name = pair.Key;
        prop.Type = InferBlenderPropertyType(pair.Key, pair.Value);
        if (!ApplyBlenderValue(pair.Value, prop.Type, prop))
            return false;
        if (prop.Type == kBlenderPidToken)
        {
            for (UInt32 s = 0; s < prop.TokenValues[1] && setPos < orderedSets.size(); ++s)
                prop.Sets.push_back(orderedSets[setPos++]);
            prop.TokenValues[1] = (UInt32)prop.Sets.size();
        }
        props.push_back(prop);
        return true;
    };
    if (general && !general->Pairs.empty())
    {
        CBlenderProperty marker;
        marker.Type = kBlenderPidMarker;
        marker.Name = "General";
        props.push_back(marker);
        for (size_t i = 0; i < general->Pairs.size(); ++i)
            if (!appendProp(general->Pairs[i]))
                return false;
    }
    if (baseTexture && !baseTexture->Pairs.empty())
    {
        CBlenderProperty marker;
        marker.Type = kBlenderPidMarker;
        marker.Name = "Base Texture";
        props.push_back(marker);
        for (size_t i = 0; i < baseTexture->Pairs.size(); ++i)
            if (!appendProp(baseTexture->Pairs[i]))
                return false;
    }
    if (properties)
    {
        for (size_t i = 0; i < properties->Pairs.size(); ++i)
        {
            if (EqualsNoCaseAscii(properties->Pairs[i].Key, "class"))
            {
                CBlenderProperty marker;
                marker.Type = kBlenderPidMarker;
                marker.Name = properties->Pairs[i].Value;
                props.push_back(marker);
                continue;
            }
            if (!appendProp(properties->Pairs[i]))
                return false;
        }
    }
    ReorderNewBlenderProps(cls, props);
    return BuildBlenderBytes(cls, blenderName, computer, ctime, version, props, out);
}

static bool BuildShadersFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    bool keepEmptyConstants = false;
    bool keepEmptyMatrices = false;
    std::vector<CUpdateEntry> binFiles;
    struct CNamedData
    {
        std::string Path;
        std::vector<Byte> Data;
    };
    std::vector<CNamedData> constantEntries;
    std::vector<CNamedData> matrixEntries;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (files[i].IsDir)
        {
            if (lower == "constants")
                keepEmptyConstants = true;
            else if (lower == "matrices")
                keepEmptyMatrices = true;
            continue;
        }
        if (lower == "constants.bin" || lower == "matrices.bin"
            || (StartsWithNoCaseAscii(files[i].Path, "BLENDERS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin")))
        {
            binFiles.push_back(files[i]);
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "CONSTANTS\\") && EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CNamedData entry;
            entry.Path = ToLowerAscii(files[i].Path);
            if (!BuildShaderConstantEntryFromLtx(files[i], entry.Data))
                return false;
            constantEntries.push_back(entry);
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "MATRICES\\") && EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CNamedData entry;
            entry.Path = ToLowerAscii(files[i].Path);
            if (!BuildShaderMatrixEntryFromLtx(files[i], entry.Data))
                return false;
            matrixEntries.push_back(entry);
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "BLENDERS\\") && EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CUpdateEntry binEntry;
            std::string rel = files[i].Path.substr(9);
            rel.erase(rel.size() - 4);
            binEntry.Path = "BLENDERS\\" + rel + ".bin";
            if (!BuildBlenderEntryFromLtx(files[i], binEntry.Data))
                return false;
            binFiles.push_back(binEntry);
            continue;
        }
    }
    if (!constantEntries.empty())
    {
        std::stable_sort(constantEntries.begin(), constantEntries.end(),
            [](const CNamedData &a, const CNamedData &b) { return a.Path < b.Path; });
        CUpdateEntry entry;
        entry.Path = "CONSTANTS.bin";
        for (size_t i = 0; i < constantEntries.size(); ++i)
            entry.Data.insert(entry.Data.end(), constantEntries[i].Data.begin(), constantEntries[i].Data.end());
        binFiles.push_back(entry);
    }
    else if (keepEmptyConstants)
    {
        CUpdateEntry entry;
        entry.Path = "CONSTANTS.bin";
        binFiles.push_back(entry);
    }
    if (!matrixEntries.empty())
    {
        std::stable_sort(matrixEntries.begin(), matrixEntries.end(),
            [](const CNamedData &a, const CNamedData &b) { return a.Path < b.Path; });
        CUpdateEntry entry;
        entry.Path = "MATRICES.bin";
        for (size_t i = 0; i < matrixEntries.size(); ++i)
            entry.Data.insert(entry.Data.end(), matrixEntries[i].Data.begin(), matrixEntries[i].Data.end());
        binFiles.push_back(entry);
    }
    else if (keepEmptyMatrices)
    {
        CUpdateEntry entry;
        entry.Path = "MATRICES.bin";
        binFiles.push_back(entry);
    }
    return BuildShadersFromBin(binFiles, out);
}

static bool BuildShadersFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    bool hasConstants = false;
    bool hasMatrices = false;
    std::vector<Byte> constants;
    std::vector<Byte> matrices;
    struct CBlenderRec
    {
        std::string Name;
        const std::vector<Byte> *Data;
    };
    std::vector<CBlenderRec> blenders;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "constants.bin")
        {
            hasConstants = true;
            constants = files[i].Data;
            continue;
        }
        if (lower == "matrices.bin")
        {
            hasMatrices = true;
            matrices = files[i].Data;
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "BLENDERS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            const std::string name = files[i].Path.substr(9, files[i].Path.size() - 13);
            CBlenderRec b;
            b.Name = name;
            b.Data = &files[i].Data;
            blenders.push_back(b);
        }
    }
    std::vector<Byte> blenderChunk;
    std::vector<Byte> namesChunk;
    WriteLE32(namesChunk, (UInt32)blenders.size());
    for (size_t i = 0; i < blenders.size(); ++i)
    {
        if (!AppendChunk(blenderChunk, (UInt32)i, *blenders[i].Data))
            return false;
        namesChunk.insert(namesChunk.end(), blenders[i].Name.begin(), blenders[i].Name.end());
        namesChunk.push_back(0);
    }
    if (hasConstants && !AppendChunk(out, 0, constants))
        return false;
    if (hasMatrices && !AppendChunk(out, 1, matrices))
        return false;
    if (!AppendChunk(out, 2, blenderChunk))
        return false;
    if (!AppendChunk(out, 3, namesChunk))
        return false;
    return true;
}

static UInt32 SwapLanimLegacyColor(UInt32 color)
{
    return (color & 0xFF00FF00U)
        | ((color & 0x00FF0000U) >> 16)
        | ((color & 0x000000FFU) << 16);
}

static bool ParseLanims(const std::vector<Byte> &file,
    const std::vector<CChunk> &top,
    bool binMode,
    CObjectVector<CItem> &items)
{
    const CChunk *versionChunk = FindChunkById(top, 0);
    const CChunk *itemsChunk = FindChunkById(top, 1);
    if (!itemsChunk)
        return false;
    // Legacy lanims omit the top-level version chunk; xray-monolith treats that as version 0.
    UInt16 version = 0;
    if (versionChunk)
    {
        if (versionChunk->Size < 2)
            return false;
        version = ReadLE16(&file[(size_t)versionChunk->DataOffset]);
    }
    std::vector<CChunk> animChunks;
    if (!ParseChunks(file, itemsChunk->DataOffset, itemsChunk->Size, animChunks))
        return false;
    for (size_t i = 0; i < animChunks.size(); ++i)
    {
        if (binMode)
        {
            UString p = L"LANIMS\\";
            p += MakeIndexedName(L"item_", i);
            p += L".bin";
            AddRawItem(items, file, p, animChunks[i].DataOffset, animChunks[i].Size);
            continue;
        }
        std::vector<CChunk> sub;
        if (!ParseChunks(file, animChunks[i].DataOffset, animChunks[i].Size, sub))
            return false;
        const CChunk *hdr = FindChunkById(sub, 1);
        const CChunk *keys = FindChunkById(sub, 2);
        if (!hdr || !keys)
            return false;
        UInt64 pos = hdr->DataOffset;
        const UInt64 end = hdr->DataOffset + hdr->Size;
        std::string nameA;
        if (!ReadCStringAdv(file, pos, end, nameA) || end - pos < 8)
            return false;
        const float fps = ReadLEFloat(&file[(size_t)pos]);
        pos += 4;
        const UInt32 frameCount = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        if (pos != end)
            return false;
        std::string text;
        text += "[header]\n";
        text += "name = "; text += nameA; text += "\n";
        text += "fps = "; text += FormatFloat(fps); text += "\n";
        text += "frame_count = "; text += std::to_string(frameCount); text += "\n\n";
        pos = keys->DataOffset;
        const UInt64 keysEnd = keys->DataOffset + keys->Size;
        if (keysEnd - pos < 4)
            return false;
        const UInt32 count = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        text += "[keys]\n";
        text += "keys_count = "; text += std::to_string(count); text += "\n\n";
        for (UInt32 k = 0; k < count; ++k)
        {
            if (keysEnd - pos < 8)
                return false;
            const UInt32 frame = ReadLE32(&file[(size_t)pos]);
            UInt32 color = ReadLE32(&file[(size_t)pos + 4]);
            if (version == 0)
                color = SwapLanimLegacyColor(color);
            pos += 8;
            text += std::to_string(k); text += ":frame = "; text += std::to_string(frame); text += "\n";
            text += std::to_string(k); text += ":color = "; text += std::to_string(color); text += "\n\n";
        }
        UString outPath = PathFromAnsi(nameA, L"lanim");
        if (outPath.IsEmpty())
            outPath = MakeIndexedName(L"lanim_", i);
        NormalizePath(outPath);
        outPath += L".ltx";
        AddTextItemFromByteRange(items, outPath, text, file, animChunks[i].DataOffset, animChunks[i].Size);
    }
    return true;
}

static bool TryValidateLanimEntry(const std::vector<Byte> &data)
{
    std::vector<CChunk> sub;
    if (!ParseChunks(data, 0, data.size(), sub))
        return false;
    const CChunk *hdr = FindChunkById(sub, 1);
    const CChunk *keys = FindChunkById(sub, 2);
    if (!hdr || !keys)
        return false;
    UInt64 pos = hdr->DataOffset;
    const UInt64 end = hdr->DataOffset + hdr->Size;
    std::string nameA;
    if (!ReadCStringAdv(data, pos, end, nameA) || end - pos < 8)
        return false;
    pos += 8;
    if (pos != end)
        return false;
    pos = keys->DataOffset;
    const UInt64 keysEnd = keys->DataOffset + keys->Size;
    if (keysEnd - pos < 4)
        return false;
    const UInt32 count = ReadLE32(&data[(size_t)pos]);
    pos += 4;
    if ((UInt64)count * 8ULL > keysEnd - pos)
        return false;
    pos += (UInt64)count * 8ULL;
    return pos == keysEnd;
}

static bool BuildLanimsFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    struct CLanimRec
    {
        int Order;
        std::string Path;
        const std::vector<Byte> *Data;
    };
    std::vector<CLanimRec> entries;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (!StartsWithNoCaseAscii(files[i].Path, "LANIMS\\") || !EndsWithNoCaseAscii(files[i].Path, ".bin"))
            continue;
        if (!TryValidateLanimEntry(files[i].Data))
            return false;
        CLanimRec rec;
        rec.Order = INT_MAX;
        rec.Path = ToLowerAscii(files[i].Path);
        rec.Data = &files[i].Data;
        const std::string name = rec.Path.substr(7, rec.Path.size() - 11);
        if (StartsWithNoCaseAscii(name, "item_"))
        {
            const char *num = name.c_str() + 5;
            char *end = NULL;
            const long parsed = strtol(num, &end, 10);
            if (end != num && *end == '\0' && parsed >= 0 && parsed <= INT_MAX)
                rec.Order = (int)parsed;
        }
        entries.push_back(rec);
    }
    if (entries.empty())
        return false;
    std::stable_sort(entries.begin(), entries.end(),
        [](const CLanimRec &a, const CLanimRec &b)
        {
            if (a.Order != b.Order)
                return a.Order < b.Order;
            return a.Path < b.Path;
        });
    std::vector<Byte> version;
    WriteLE16(version, 1);
    std::vector<Byte> itemsChunk;
    for (size_t i = 0; i < entries.size(); ++i)
        if (!AppendChunk(itemsChunk, (UInt32)i, *entries[i].Data))
            return false;
    if (!AppendChunk(out, 0, version))
        return false;
    if (!AppendChunk(out, 1, itemsChunk))
        return false;
    return true;
}

static bool BuildLanimEntryFromLtx(const CUpdateEntry &file, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    const CLtxSection *header = FindSectionNoCase(doc, "header");
    const CLtxSection *keys = FindSectionNoCase(doc, "keys");
    if (!header || !keys)
        return false;
    const std::string name = GetPathWithoutExtAscii(file.Path);
    const std::string *value = FindFirstValueNoCase(header, "name");
    (void)value;
    float fps = 0;
    value = FindFirstValueNoCase(header, "fps");
    if (!value || !TryParseFloatText(*value, fps))
        return false;
    UInt32 frameCount = 0;
    value = FindFirstValueNoCase(header, "frame_count");
    if (!value || !TryParseUInt32Text(*value, frameCount))
        return false;
    UInt32 keyCount = 0;
    value = FindFirstValueNoCase(keys, "keys_count");
    if (!value || !TryParseUInt32Text(*value, keyCount))
        return false;
    std::vector<Byte> hdr;
    AppendCString(hdr, name);
    WriteLEFloat(hdr, fps);
    WriteLE32(hdr, frameCount);
    std::vector<Byte> keysChunk;
    WriteLE32(keysChunk, keyCount);
    for (UInt32 i = 0; i < keyCount; ++i)
    {
        std::string field;
        UInt32 frame = 0;
        UInt32 color = 0;
        if (!TryGetIndexedValue(keys, i, "frame", field) || !TryParseUInt32Text(field, frame))
            return false;
        if (!TryGetIndexedValue(keys, i, "color", field) || !TryParseUInt32Text(field, color))
            return false;
        WriteLE32(keysChunk, frame);
        WriteLE32(keysChunk, color);
    }
    out.clear();
    if (!AppendChunk(out, 1, hdr))
        return false;
    if (!AppendChunk(out, 2, keysChunk))
        return false;
    return true;
}

static bool BuildLanimsFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    std::vector<CUpdateEntry> binFiles;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (StartsWithNoCaseAscii(files[i].Path, "LANIMS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            binFiles.push_back(files[i]);
            continue;
        }
        if (EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CUpdateEntry entry;
            entry.Path = "LANIMS\\" + GetPathStemAscii(files[i].Path) + ".bin";
            if (!BuildLanimEntryFromLtx(files[i], entry.Data))
                return false;
            binFiles.push_back(entry);
        }
    }
    return BuildLanimsFromBin(binFiles, out);
}

static bool ParseSoundEnvironment(const std::vector<Byte> &file,
    const std::vector<CChunk> &top,
    bool binMode,
    CObjectVector<CItem> &items)
{
    if (top.empty())
        return false;
    for (size_t i = 0; i < top.size(); ++i)
    {
        UInt64 pos = top[i].DataOffset;
        const UInt64 end = top[i].DataOffset + top[i].Size;
        if (end - pos < 4)
            return false;
        const UInt32 version = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        std::string nameA;
        if (!ReadCStringAdv(file, pos, end, nameA))
            return false;
        if (binMode)
        {
            UString path = L"SENVIRONMENT\\";
            UString name = PathFromAnsi(nameA, L"env");
            if (name.IsEmpty())
                name = MakeIndexedName(L"env_", i);
            NormalizePath(name);
            path += name;
            path += L".bin";
            AddRawItem(items, file, path, top[i].DataOffset, top[i].Size);
            continue;
        }
        if (end - pos < 12ULL * 4ULL)
            return false;
        float vals[12];
        for (unsigned f = 0; f < 12; ++f)
        {
            vals[f] = ReadLEFloat(&file[(size_t)pos]);
            pos += 4;
        }
        UInt32 preset = 0;
        bool hasPreset = false;
        bool hasExtended = false;
        float extVals[12] = {};
        UInt32 decayHfLimit = 0;
        if (version == 3)
        {
            // Older engines store only the 12 common floats in v3; earlier plugin builds
            // also wrote a trailing preset field. Accept both layouts.
            if (end - pos == 4)
            {
                preset = ReadLE32(&file[(size_t)pos]);
                pos += 4;
                hasPreset = true;
            }
            else if (pos != end)
            {
                return false;
            }
        }
        else
        {
            if (end - pos < 4)
                return false;
            preset = ReadLE32(&file[(size_t)pos]);
            pos += 4;
            hasPreset = true;
        }
        if (version == 5)
        {
            if (end - pos < 52)
                return false;
            for (unsigned f = 0; f < 3; ++f)
            {
                extVals[f] = ReadLEFloat(&file[(size_t)pos]);
                pos += 4;
            }
            decayHfLimit = ReadLE32(&file[(size_t)pos]);
            pos += 4;
            for (unsigned f = 3; f < 12; ++f)
            {
                extVals[f] = ReadLEFloat(&file[(size_t)pos]);
                pos += 4;
            }
            hasExtended = true;
        }
        if (pos != end)
            return false;
        std::string text;
        text += "[header]\n";
        text += "name = "; text += nameA; text += "\n";
        text += "version = "; text += std::to_string(version); text += "\n\n";
        text += "[environment]\n";
        text += "size = "; text += FormatFloatPrec(vals[9], 5); text += "\n";
        text += "diffusion = "; text += FormatFloatPrec(vals[10], 5); text += "\n";
        if (hasPreset)
        {
            text += "preset_id = "; text += std::to_string(preset); text += "\n";
        }
        text += "\n";
        text += "[room]\n";
        text += "room = "; text += FormatFloatPrec(vals[0], 5); text += "\n";
        text += "room_hf = "; text += FormatFloatPrec(vals[1], 5); text += "\n\n";
        text += "[distance_effects]\n";
        text += "room_rolloff_factor = "; text += FormatFloatPrec(vals[2], 5); text += "\n";
        text += "air_absorption_hf = "; text += FormatFloatPrec(vals[11], 5); text += "\n\n";
        text += "[decay]\n";
        text += "decay_time = "; text += FormatFloatPrec(vals[3], 5); text += "\n";
        text += "decay_hf_ratio = "; text += FormatFloatPrec(vals[4], 5); text += "\n\n";
        text += "[reflections]\n";
        text += "reflections = "; text += FormatFloatPrec(vals[5], 5); text += "\n";
        text += "reflections_delay = "; text += FormatFloatPrec(vals[6], 5); text += "\n\n";
        text += "[reverb]\n";
        text += "reverb = "; text += FormatFloatPrec(vals[7], 5); text += "\n";
        text += "reverb_delay = "; text += FormatFloatPrec(vals[8], 5); text += "\n";
        if (hasExtended)
        {
            text += "\n[extended]\n";
            text += "room_lf = "; text += FormatFloatPrec(extVals[0], 5); text += "\n";
            text += "reflections_pan_x = "; text += FormatFloatPrec(extVals[1], 5); text += "\n";
            text += "reverb_pan_x = "; text += FormatFloatPrec(extVals[2], 5); text += "\n";
            text += "decay_hf_limit = "; text += std::to_string(decayHfLimit); text += "\n";
            text += "echo_time = "; text += FormatFloatPrec(extVals[3], 5); text += "\n";
            text += "echo_depth = "; text += FormatFloatPrec(extVals[4], 5); text += "\n";
            text += "reverb_delay_ex = "; text += FormatFloatPrec(extVals[5], 5); text += "\n";
            text += "decay_lf_ratio = "; text += FormatFloatPrec(extVals[6], 5); text += "\n";
            text += "modulation_time = "; text += FormatFloatPrec(extVals[7], 5); text += "\n";
            text += "modulation_depth = "; text += FormatFloatPrec(extVals[8], 5); text += "\n";
            text += "hf_reference = "; text += FormatFloatPrec(extVals[9], 5); text += "\n";
            text += "lf_reference = "; text += FormatFloatPrec(extVals[10], 5); text += "\n";
            text += "density = "; text += FormatFloatPrec(extVals[11], 5); text += "\n";
        }
        UString outPath = PathFromAnsi(nameA, L"env");
        if (outPath.IsEmpty())
            outPath = MakeIndexedName(L"env_", i);
        NormalizePath(outPath);
        outPath += L".ltx";
        AddTextItemFromByteRange(items, outPath, text, file, top[i].DataOffset, top[i].Size);
    }
    return true;
}

static bool TryReadSoundEnvironmentEntryName(const std::vector<Byte> &data, std::string &name)
{
    name.clear();
    if (data.size() < 4)
        return false;
    UInt64 pos = 4;
    const UInt64 end = data.size();
    return ReadCStringAdv(data, pos, end, name) && !name.empty();
}

static bool TryDescribeSoundEnvironmentLayout(const std::vector<Byte> &data,
    UInt32 &version,
    bool &hasPreset,
    bool &hasExtended)
{
    version = 0;
    hasPreset = false;
    hasExtended = false;
    if (data.size() < 4)
        return false;
    version = ReadLE32(data.data());
    if (version < 3)
        return false;
    UInt64 pos = 4;
    const UInt64 end = data.size();
    std::string nameA;
    if (!ReadCStringAdv(data, pos, end, nameA) || end - pos < 12ULL * 4ULL)
        return false;
    pos += 12ULL * 4ULL;
    if (version == 3)
    {
        if (end - pos == 4)
        {
            hasPreset = true;
            pos += 4;
        }
        else if (pos != end)
        {
            return false;
        }
        return pos == end;
    }
    if (end - pos < 4)
        return false;
    hasPreset = true;
    pos += 4;
    // IX-Ray extends version 5 with an additional fixed-size tail.
    if (version == 5)
    {
        if (end - pos < 52)
            return false;
        hasExtended = true;
        pos += 52;
    }
    return pos == end;
}

static bool TryValidateSoundEnvironmentEntry(const std::vector<Byte> &data)
{
    UInt32 version = 0;
    bool hasPreset = false;
    bool hasExtended = false;
    return TryDescribeSoundEnvironmentLayout(data, version, hasPreset, hasExtended);
}

static bool BuildSoundEnvironmentFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    std::vector<const std::vector<Byte> *> entries;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (StartsWithNoCaseAscii(files[i].Path, "SENVIRONMENT\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            if (!TryValidateSoundEnvironmentEntry(files[i].Data))
                return false;
            entries.push_back(&files[i].Data);
        }
    }
    if (entries.empty())
        return false;
    for (size_t i = 0; i < entries.size(); ++i)
        if (!AppendChunk(out, (UInt32)i, *entries[i]))
            return false;
    return true;
}

static bool BuildSoundEnvironmentEntryFromLtx(const CUpdateEntry &file, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    const CLtxSection *header = FindSectionNoCase(doc, "header");
    if (!header)
        return false;
    const std::string name = GetPathWithoutExtAscii(file.Path);
    const std::string *value = FindFirstValueNoCase(header, "name");
    (void)value;
    UInt32 version = 4;
    value = FindFirstValueNoCase(header, "version");
    // Default to the legacy engine's native layout when the LTX omits a version.
    if (value && !TryParseUInt32Text(*value, version))
        return false;
    if (version < 3)
        return false;
    static const struct CFloatKey { const char *Section; const char *Key; } kFloatKeys[12] =
    {
        { "room", "room" },
        { "room", "room_hf" },
        { "distance_effects", "room_rolloff_factor" },
        { "decay", "decay_time" },
        { "decay", "decay_hf_ratio" },
        { "reflections", "reflections" },
        { "reflections", "reflections_delay" },
        { "reverb", "reverb" },
        { "reverb", "reverb_delay" },
        { "environment", "size" },
        { "environment", "diffusion" },
        { "distance_effects", "air_absorption_hf" }
    };
    float vals[12] = {};
    for (unsigned i = 0; i < 12; ++i)
    {
        std::string num;
        if (!TryGetValueNoCase(doc, kFloatKeys[i].Section, kFloatKeys[i].Key, num) || !TryParseFloatText(num, vals[i]))
            return false;
    }
    UInt32 preset = 0;
    bool hasPresetKey = false;
    const CLtxSection *env = FindSectionNoCase(doc, "environment");
    value = FindFirstValueNoCase(env, "preset_id");
    if (value)
    {
        if (!TryParseUInt32Text(*value, preset))
            return false;
        hasPresetKey = true;
    }
    bool hasExtended = false;
    float extVals[12] = {};
    UInt32 decayHfLimit = 0;
    if (version == 5)
    {
        std::string num;
        if (!TryGetValueNoCase(doc, "extended", "room_lf", num) || !TryParseFloatText(num, extVals[0]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "reflections_pan_x", num) || !TryParseFloatText(num, extVals[1]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "reverb_pan_x", num) || !TryParseFloatText(num, extVals[2]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "decay_hf_limit", num) || !TryParseUInt32Text(num, decayHfLimit))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "echo_time", num) || !TryParseFloatText(num, extVals[3]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "echo_depth", num) || !TryParseFloatText(num, extVals[4]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "reverb_delay_ex", num) || !TryParseFloatText(num, extVals[5]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "decay_lf_ratio", num) || !TryParseFloatText(num, extVals[6]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "modulation_time", num) || !TryParseFloatText(num, extVals[7]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "modulation_depth", num) || !TryParseFloatText(num, extVals[8]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "hf_reference", num) || !TryParseFloatText(num, extVals[9]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "lf_reference", num) || !TryParseFloatText(num, extVals[10]))
            return false;
        if (!TryGetValueNoCase(doc, "extended", "density", num) || !TryParseFloatText(num, extVals[11]))
            return false;
        hasExtended = true;
    }
    const bool writePreset = (version != 3) || hasPresetKey;
    out.clear();
    WriteLE32(out, version);
    AppendCString(out, name);
    for (unsigned i = 0; i < 12; ++i)
        WriteLEFloat(out, vals[i]);
    if (writePreset)
        WriteLE32(out, preset);
    if (hasExtended)
    {
        for (unsigned i = 0; i < 3; ++i)
            WriteLEFloat(out, extVals[i]);
        WriteLE32(out, decayHfLimit);
        for (unsigned i = 3; i < 12; ++i)
            WriteLEFloat(out, extVals[i]);
    }
    return true;
}

static bool BuildSoundEnvironmentFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    std::vector<CUpdateEntry> binFiles;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (StartsWithNoCaseAscii(files[i].Path, "SENVIRONMENT\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            binFiles.push_back(files[i]);
            continue;
        }
        if (EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CUpdateEntry entry;
            entry.Path = "SENVIRONMENT\\" + GetPathStemAscii(files[i].Path) + ".bin";
            if (!BuildSoundEnvironmentEntryFromLtx(files[i], entry.Data))
                return false;
            binFiles.push_back(entry);
        }
    }
    return BuildSoundEnvironmentFromBin(binFiles, out);
}

static std::string ShaderXrlcFlagsToCsv(UInt32 flags)
{
    static const struct CFlagName
    {
        UInt32 Mask;
        const char *Name;
    } kFlagNames[] =
    {
        { 0x1,  "CSF_COLLISION" },
        { 0x2,  "CSF_RENDERING" },
        { 0x4,  "CSF_OPTIMIZE_UV" },
        { 0x8,  "CSF_VERTEX_LIGHT" },
        { 0x10, "CSF_CAST_SHADOW" },
        { 0x20, "CSF_UNKNOWN_1" },
        { 0x40, "CSF_UNKNOWN_2" }
    };
    std::string out;
    for (unsigned i = 0; i < Z7_ARRAY_SIZE(kFlagNames); ++i)
    {
        if ((flags & kFlagNames[i].Mask) == 0)
            continue;
        out += kFlagNames[i].Name;
        out += ',';
    }
    return out;
}

static bool TryParseShaderXrlcFlagsText(const std::string &value, UInt32 &flags)
{
    flags = 0;
    std::vector<std::string> tokens;
    SplitCsvTokens(value, tokens);
    for (size_t i = 0; i < tokens.size(); ++i)
    {
        if (EqualsNoCaseAscii(tokens[i], "CSF_COLLISION"))
        {
            flags |= 0x1;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_RENDERING"))
        {
            flags |= 0x2;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_OPTIMIZE_UV"))
        {
            flags |= 0x4;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_VERTEX_LIGHT"))
        {
            flags |= 0x8;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_CAST_SHADOW"))
        {
            flags |= 0x10;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_UNKNOWN_1"))
        {
            flags |= 0x20;
            continue;
        }
        if (EqualsNoCaseAscii(tokens[i], "CSF_UNKNOWN_2"))
        {
            flags |= 0x40;
            continue;
        }
        UInt32 numeric = 0;
        if (!TryParseUInt32Text(tokens[i], numeric))
            return false;
        flags |= numeric;
    }
    return true;
}

static bool ParseShadersXrlc(const std::vector<Byte> &file,
    bool binMode,
    CObjectVector<CItem> &items)
{
    if ((file.size() % 0x90) != 0)
        return false;
    const size_t count = file.size() / 0x90;
    if (binMode)
    {
        for (size_t i = 0; i < count; ++i)
        {
            const UInt64 off = (UInt64)i * 0x90ULL;
            UString name = PathFromAnsi(ReadFixedCString(file, off, 0x80), L"shader");
            if (name.IsEmpty())
                name = MakeIndexedName(L"shader_", i);
            NormalizePath(name);
            UString path = L"SHADERS_XRLC\\";
            path += name;
            path += L".bin";
            AddRawItem(items, file, path, off, 0x90);
        }
        return true;
    }
    std::string text;
    text += "[shaders_xrlc]\n";
    text += "count = "; text += std::to_string(count); text += "\n";
    for (size_t i = 0; i < count; ++i)
    {
        const UInt64 off = (UInt64)i * 0x90ULL;
        const std::string name = ReadFixedCString(file, off, 0x80);
        const UInt32 flags = ReadLE32(&file[(size_t)(off + 0x80)]);
        const float translucency = ReadLEFloat(&file[(size_t)(off + 0x84)]);
        const float ambient = ReadLEFloat(&file[(size_t)(off + 0x88)]);
        const float lmDensity = ReadLEFloat(&file[(size_t)(off + 0x8C)]);
        text += "["; text += std::to_string(i); text += "]\n";
        text += "name = "; text += name; text += "\n";
        text += "flags = "; text += ShaderXrlcFlagsToCsv(flags); text += "\n";
        text += "translucency = "; text += FormatFloatPrec(translucency, 5); text += "\n";
        text += "ambient = "; text += FormatFloatPrec(ambient, 5); text += "\n";
        text += "lm_density = "; text += FormatFloatPrec(lmDensity, 5); text += "\n";
    }
    AddTextItem(items, L"shaders_xrlc.ltx", text, file);
    return true;
}

static bool BuildShadersXrlcFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (!StartsWithNoCaseAscii(files[i].Path, "SHADERS_XRLC\\") || !EndsWithNoCaseAscii(files[i].Path, ".bin"))
            continue;
        if (files[i].Data.size() != 0x90)
            return false;
        std::vector<Byte> record = files[i].Data;
        const std::string pathName = files[i].Path.substr(13, files[i].Path.size() - 17);
        std::string storedName = ReadFixedCString(record, 0, 0x80);
        NormalizePathA(storedName);
        // The archive path is authoritative for new entries and explicit renames.
        if (ToLowerAscii(storedName) != ToLowerAscii(pathName))
            SetFixedCString(record.data(), 0x80, pathName);
        out.insert(out.end(), record.begin(), record.end());
    }
    return true;
}

static bool BuildShadersXrlcFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    const CUpdateEntry *root = NULL;
    std::vector<CUpdateEntry> binFiles;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "shaders_xrlc.ltx")
        {
            root = &files[i];
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "SHADERS_XRLC\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
            binFiles.push_back(files[i]);
    }
    if (!root)
        return BuildShadersXrlcFromBin(binFiles, out);
    CLtxDocument doc;
    if (!ParseLtxDocument(root->Data, doc))
        return false;
    const CLtxSection *summary = FindSectionNoCase(doc, "shaders_xrlc");
    UInt32 count = 0;
    const std::string *value = FindFirstValueNoCase(summary, "count");
    if (value && !TryParseUInt32Text(*value, count))
        return false;
    const size_t templateCount = root->TemplateBytes.size() / 0x90;
    if (count == 0)
        count = (UInt32)templateCount;
    out.clear();
    out.reserve((size_t)count * 0x90);
    for (UInt32 i = 0; i < count; ++i)
    {
        const std::string sectionName = std::to_string((unsigned long long)i);
        const CLtxSection *section = NULL;
        for (size_t s = 0; s < doc.Sections.size(); ++s)
        {
            if (doc.Sections[s].Name == sectionName)
            {
                section = &doc.Sections[s];
                break;
            }
        }
        std::string name;
        UInt32 flags = 0;
        float translucency = 0;
        float ambient = 0;
        float lmDensity = 0;
        const bool hasTemplate = ((size_t)i < templateCount) && root->TemplateBytes.size() >= ((size_t)i + 1) * 0x90;
        if (hasTemplate)
        {
            const size_t off = (size_t)i * 0x90;
            name = ReadFixedCString(root->TemplateBytes, off, 0x80);
            flags = ReadLE32(&root->TemplateBytes[off + 0x80]);
            translucency = ReadLEFloat(&root->TemplateBytes[off + 0x84]);
            ambient = ReadLEFloat(&root->TemplateBytes[off + 0x88]);
            lmDensity = ReadLEFloat(&root->TemplateBytes[off + 0x8C]);
        }
        if (section)
        {
            value = FindFirstValueNoCase(section, "name");
            if (value)
                name = *value;
            value = FindFirstValueNoCase(section, "flags");
            if (value)
            {
                if (!hasTemplate || TrimAscii(*value) != ShaderXrlcFlagsToCsv(flags))
                {
                    UInt32 parsedFlags = 0;
                    if (!TryParseShaderXrlcFlagsText(*value, parsedFlags))
                        return false;
                    flags = parsedFlags;
                }
            }
            value = FindFirstValueNoCase(section, "translucency");
            if (value && !TryParseFloatText(*value, translucency))
                return false;
            value = FindFirstValueNoCase(section, "ambient");
            if (value && !TryParseFloatText(*value, ambient))
                return false;
            value = FindFirstValueNoCase(section, "lm_density");
            if (value && !TryParseFloatText(*value, lmDensity))
                return false;
        }
        AppendFixedCString(out, name, 0x80);
        WriteLE32(out, flags);
        WriteLEFloat(out, translucency);
        WriteLEFloat(out, ambient);
        WriteLEFloat(out, lmDensity);
    }
    return true;
}

static std::string FlagsToCsv(UInt32 value, const CNamedFlag *flags, size_t numFlags)
{
    std::string out;
    UInt32 remaining = value;
    for (size_t i = 0; i < numFlags; ++i)
    {
        if ((remaining & flags[i].Mask) == flags[i].Mask)
        {
            if (!out.empty())
                out += ",";
            out += flags[i].Name;
            remaining &= ~flags[i].Mask;
        }
    }
    if (remaining != 0)
    {
        if (!out.empty())
            out += ",";
        std::ostringstream ss;
        ss << "0x" << std::uppercase << std::hex << remaining;
        out += ss.str();
    }
    return out;
}

static bool ParseSingleCStringChunk(const std::vector<Byte> &file, const CChunk &chunk, std::string &out)
{
    UInt64 pos = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    if (!ReadCStringAdv(file, pos, end, out))
        return false;
    return pos == end;
}

struct CGameMtlMaterial
{
    UInt32 Id = 0;
    std::string Name;
    std::string Desc;
    UInt32 Flags = 0;
    float Phys[5] = { 0, 0, 0, 0, 0 };
    float Factors[4] = { 0, 0, 0, 0 };
    bool HasShooting = false;
    float Shooting = 0;
    bool HasFlotation = false;
    float Flotation = 0;
    bool HasInjury = false;
    float Injury = 0;
    bool HasDensity = false;
    float Density = 0;
    UInt64 RawOffset = 0;
    UInt32 RawSize = 0;
};

struct CGameMtlPair
{
    UInt32 Mtl0 = 0;
    UInt32 Mtl1 = 0;
    UInt32 Id = 0;
    UInt32 ParentId = 0xFFFFFFFF;
    UInt32 OwnProps = 0;
    bool HasUnk1 = false;
    UInt32 Unk1 = 0;
    bool HasUnk2 = false;
    std::string Unk2;
    std::string Breaking;
    std::string Step;
    std::string CollideSounds;
    std::string CollideParticles;
    std::string CollideMarks;
    UInt64 RawOffset = 0;
    UInt32 RawSize = 0;
};

static bool ParseGameMtlMaterialDef(const std::vector<Byte> &file, const CChunk &chunk, CGameMtlMaterial &mat)
{
    mat = CGameMtlMaterial();
    mat.RawOffset = chunk.DataOffset;
    mat.RawSize = chunk.Size;
    std::vector<CChunk> sub;
    if (!ParseChunks(file, chunk.DataOffset, chunk.Size, sub))
        return false;
    bool hasMain = false;
    bool hasFlags = false;
    bool hasPhysics = false;
    bool hasFactors = false;
    for (size_t i = 0; i < sub.size(); ++i)
    {
        const CChunk &sc = sub[i];
        switch (sc.Id)
        {
            case 0x1000:
            {
                UInt64 pos = sc.DataOffset;
                const UInt64 end = sc.DataOffset + sc.Size;
                if (end - pos < 4)
                    return false;
                mat.Id = ReadLE32(&file[(size_t)pos]);
                pos += 4;
                if (!ReadCStringAdv(file, pos, end, mat.Name))
                    return false;
                if (pos != end)
                    return false;
                hasMain = true;
                break;
            }
            case 0x1001:
                if (sc.Size != 4)
                    return false;
                mat.Flags = ReadLE32(&file[(size_t)sc.DataOffset]);
                hasFlags = true;
                break;
            case 0x1002:
                if (sc.Size != 20)
                    return false;
                for (unsigned k = 0; k < 5; ++k)
                    mat.Phys[k] = ReadLEFloat(&file[(size_t)sc.DataOffset + k * 4]);
                hasPhysics = true;
                break;
            case 0x1003:
                if (sc.Size != 16)
                    return false;
                for (unsigned k = 0; k < 4; ++k)
                    mat.Factors[k] = ReadLEFloat(&file[(size_t)sc.DataOffset + k * 4]);
                hasFactors = true;
                break;
            case 0x1004:
                if (sc.Size != 4)
                    return false;
                mat.HasFlotation = true;
                mat.Flotation = ReadLEFloat(&file[(size_t)sc.DataOffset]);
                break;
            case 0x1005:
                if (!ParseSingleCStringChunk(file, sc, mat.Desc))
                    return false;
                break;
            case 0x1006:
                if (sc.Size != 4)
                    return false;
                mat.HasInjury = true;
                mat.Injury = ReadLEFloat(&file[(size_t)sc.DataOffset]);
                break;
            case 0x1007:
                if (sc.Size != 4)
                    return false;
                mat.HasDensity = true;
                mat.Density = ReadLEFloat(&file[(size_t)sc.DataOffset]);
                break;
            case 0x1008:
                if (sc.Size != 4)
                    return false;
                mat.HasShooting = true;
                mat.Shooting = ReadLEFloat(&file[(size_t)sc.DataOffset]);
                break;
            default:
                return false;
        }
    }
    return hasMain && hasFlags && hasPhysics && hasFactors;
}

static bool ParseGameMtlPairDef(const std::vector<Byte> &file, const CChunk &chunk, CGameMtlPair &pair)
{
    pair = CGameMtlPair();
    pair.RawOffset = chunk.DataOffset;
    pair.RawSize = chunk.Size;
    std::vector<CChunk> sub;
    if (!ParseChunks(file, chunk.DataOffset, chunk.Size, sub))
        return false;
    bool hasPair = false;
    for (size_t i = 0; i < sub.size(); ++i)
    {
        const CChunk &sc = sub[i];
        switch (sc.Id)
        {
            case 0x1000:
                if (sc.Size != 20)
                    return false;
                pair.Mtl0 = ReadLE32(&file[(size_t)sc.DataOffset]);
                pair.Mtl1 = ReadLE32(&file[(size_t)sc.DataOffset + 4]);
                pair.Id = ReadLE32(&file[(size_t)sc.DataOffset + 8]);
                pair.ParentId = ReadLE32(&file[(size_t)sc.DataOffset + 12]);
                pair.OwnProps = ReadLE32(&file[(size_t)sc.DataOffset + 16]);
                hasPair = true;
                break;
            case 0x1001:
                if (sc.Size != 4)
                    return false;
                pair.HasUnk1 = true;
                pair.Unk1 = ReadLE32(&file[(size_t)sc.DataOffset]);
                break;
            case 0x1002:
                if (!ParseSingleCStringChunk(file, sc, pair.Breaking))
                    return false;
                break;
            case 0x1003:
                if (!ParseSingleCStringChunk(file, sc, pair.Step))
                    return false;
                break;
            case 0x1004:
                if (!ParseSingleCStringChunk(file, sc, pair.Unk2))
                    return false;
                pair.HasUnk2 = true;
                break;
            case 0x1005:
            {
                UInt64 pos = sc.DataOffset;
                const UInt64 end = sc.DataOffset + sc.Size;
                if (!ReadCStringAdv(file, pos, end, pair.CollideSounds)
                    || !ReadCStringAdv(file, pos, end, pair.CollideParticles)
                    || !ReadCStringAdv(file, pos, end, pair.CollideMarks))
                    return false;
                if (pos != end)
                    return false;
                break;
            }
            default:
                return false;
        }
    }
    return hasPair;
}

static std::string GameMtlMaterialFlagsToText(UInt32 flags)
{
    static const CNamedFlag kFlags[] =
    {
        { "MF_BREAKABLE", 0x1 },
        { "MF_UNK_0x2", 0x2 },
        { "MF_BOUNCEABLE", 0x4 },
        { "MF_SKIDMARK", 0x8 },
        { "MF_BLOODMARK", 0x10 },
        { "MF_CLIMABLE", 0x20 },
        { "MF_UNK_0x40", 0x40 },
        { "MF_PASSABLE", 0x80 },
        { "MF_DYNAMIC", 0x100 },
        { "MF_LIQUID", 0x200 },
        { "MF_SUPPRESS_SHADOW", 0x400 },
        { "MF_SUPPRESS_WALLMARKS", 0x800 },
        { "MF_ACTOR_OBSTACLE", 0x1000 },
        { "MF_BULLET_NO_RICOSHET", 0x2000 },
        { "MF_INJURIOUS", 0x10000000 },
        { "MF_SHOOTABLE", 0x20000000 },
        { "MF_TRANSPARENT", 0x40000000 },
        { "MF_SLOW_DOWN", 0x80000000 }
    };
    return FlagsToCsv(flags, kFlags, sizeof(kFlags) / sizeof(kFlags[0]));
}

static std::string GameMtlPairPropsToText(UInt32 props)
{
    if (props == 0xFFFFFFFF)
        return "none";
    if (props == 0)
        return "all";
    UInt32 masked = props;
    if (masked > 0xFF)
        masked &= 0x76;
    static const CNamedFlag kFlags[] =
    {
        { "MPF_BREAKING_SOUNDS", 0x2 },
        { "MPF_STEP_SOUNDS", 0x4 },
        { "MPF_COLLIDE_SOUNDS", 0x10 },
        { "MPF_COLLIDE_PARTICLES", 0x20 },
        { "MPF_COLLIDE_MARKS", 0x40 }
    };
    return FlagsToCsv(masked, kFlags, sizeof(kFlags) / sizeof(kFlags[0]));
}

static bool ParseGameMtl(const std::vector<Byte> &file,
    const std::vector<CChunk> &top,
    bool binMode,
    CObjectVector<CItem> &items)
{
    const CChunk *v = FindChunkById(top, 0x1000);
    const CChunk *a = FindChunkById(top, 0x1001);
    const CChunk *m = FindChunkById(top, 0x1002);
    const CChunk *p = FindChunkById(top, 0x1003);
    if (!v || !m || v->Size < 2)
        return false;
    const UInt16 version = ReadLE16(&file[(size_t)v->DataOffset]);
    if (version != 1)
        return false;
    UInt32 materialIndex = 0;
    UInt32 materialPairIndex = 0;
    if (a)
    {
        if (a->Size != 8)
            return false;
        materialIndex = ReadLE32(&file[(size_t)a->DataOffset]);
        materialPairIndex = ReadLE32(&file[(size_t)a->DataOffset + 4]);
    }
    std::vector<CChunk> materialChunks;
    if (!ParseChunks(file, m->DataOffset, m->Size, materialChunks))
        return false;
    std::vector<CGameMtlMaterial> materials;
    materials.reserve(materialChunks.size());
    for (size_t i = 0; i < materialChunks.size(); ++i)
    {
        CGameMtlMaterial mat;
        if (!ParseGameMtlMaterialDef(file, materialChunks[i], mat))
            return false;
        materials.push_back(mat);
    }
    std::vector<CGameMtlPair> pairs;
    if (p)
    {
        std::vector<CChunk> pairChunks;
        if (!ParseChunks(file, p->DataOffset, p->Size, pairChunks))
            return false;
        pairs.reserve(pairChunks.size());
        for (size_t i = 0; i < pairChunks.size(); ++i)
        {
            CGameMtlPair pair;
            if (!ParseGameMtlPairDef(file, pairChunks[i], pair))
                return false;
            pairs.push_back(pair);
        }
    }
    if (binMode)
    {
        AddRawItem(items, file, L"VERSION.bin", v->DataOffset, v->Size);
        if (a)
            AddRawItem(items, file, L"AUTOINC.bin", a->DataOffset, a->Size);
        for (size_t i = 0; i < materials.size(); ++i)
        {
            UString name = PathFromAnsi(materials[i].Name, L"material");
            if (name.IsEmpty())
                name = MakeIndexedName(L"material_", i);
            NormalizePath(name);
            UString path = L"MATERIALS\\";
            path += name;
            path += L".bin";
            AddRawItem(items, file, path, materials[i].RawOffset, materials[i].RawSize);
        }
        for (size_t i = 0; i < pairs.size(); ++i)
        {
            UString path = L"MATERIAL_PAIRS\\";
            std::wstring idW = std::to_wstring((unsigned long long)pairs[i].Id);
            path += idW.c_str();
            path += L".bin";
            AddRawItem(items, file, path, pairs[i].RawOffset, pairs[i].RawSize);
        }
        return true;
    }
    std::string root;
    root += "[general]\n";
    root += "version = "; root += std::to_string(version); root += "\n";
    root += "material_index = "; root += std::to_string(materialIndex); root += "\n";
    root += "material_pair_index = "; root += std::to_string(materialPairIndex); root += "\n";
    AddTextItem(items, L"game_materials.ltx", root);
    std::map<UInt32, std::string> namesById;
    for (size_t i = 0; i < materials.size(); ++i)
        namesById[materials[i].Id] = materials[i].Name;
    for (size_t i = 0; i < materials.size(); ++i)
    {
        const CGameMtlMaterial &mRef = materials[i];
        std::string text;
        text += "[general]\n";
        text += "id = "; text += std::to_string(mRef.Id); text += "\n";
        text += "name = "; text += mRef.Name; text += "\n";
        text += "description = "; text += mRef.Desc; text += "\n";
        text += "\n[flags]\n";
        text += "flags = "; text += GameMtlMaterialFlagsToText(mRef.Flags); text += "\n";
        text += "\n[physics]\n";
        text += "fPHFriction = "; text += FormatFloatPrec(mRef.Phys[0], 5); text += "\n";
        text += "fPHDamping = "; text += FormatFloatPrec(mRef.Phys[1], 5); text += "\n";
        text += "fPHSpring = "; text += FormatFloatPrec(mRef.Phys[2], 5); text += "\n";
        text += "fPHBounceStartVelocity = "; text += FormatFloatPrec(mRef.Phys[3], 5); text += "\n";
        text += "fPHBouncing = "; text += FormatFloatPrec(mRef.Phys[4], 5); text += "\n";
        text += "\n[factors]\n";
        text += "fShootFactor = "; text += FormatFloatPrec(mRef.Factors[0], 5); text += "\n";
        text += "fBounceDamageFactor = "; text += FormatFloatPrec(mRef.Factors[1], 5); text += "\n";
        text += "fVisTransparencyFactor = "; text += FormatFloatPrec(mRef.Factors[2], 5); text += "\n";
        text += "fSndOcclusionFactor = "; text += FormatFloatPrec(mRef.Factors[3], 5); text += "\n";
        if (mRef.HasShooting) { text += "fShootingMP = "; text += FormatFloatPrec(mRef.Shooting, 5); text += "\n"; }
        if (mRef.HasFlotation) { text += "fFlotationFactor = "; text += FormatFloatPrec(mRef.Flotation, 5); text += "\n"; }
        if (mRef.HasInjury) { text += "fInjuriousSpeed = "; text += FormatFloatPrec(mRef.Injury, 5); text += "\n"; }
        if (mRef.HasDensity) { text += "fDensityFactor = "; text += FormatFloatPrec(mRef.Density, 5); text += "\n\n"; }
        UString nameW = PathFromAnsi(mRef.Name, L"material");
        if (nameW.IsEmpty())
            nameW = MakeIndexedName(L"material_", i);
        NormalizePath(nameW);
        UString path = L"MATERIALS\\";
        path += nameW;
        path += L".ltx";
        AddTextItemFromByteRange(items, path, text, file, materials[i].RawOffset, materials[i].RawSize);
    }
    for (size_t i = 0; i < pairs.size(); ++i)
    {
        const CGameMtlPair &pair = pairs[i];
        std::string mtl0 = std::to_string(pair.Mtl0);
        std::string mtl1 = std::to_string(pair.Mtl1);
        std::map<UInt32, std::string>::const_iterator it0 = namesById.find(pair.Mtl0);
        if (it0 != namesById.end())
            mtl0 = it0->second;
        std::map<UInt32, std::string>::const_iterator it1 = namesById.find(pair.Mtl1);
        if (it1 != namesById.end())
            mtl1 = it1->second;
        std::string text;
        text += "[general]\n";
        text += "id = "; text += std::to_string(pair.Id); text += "\n";
        text += "parent_id = "; text += (pair.ParentId == 0xFFFFFFFF ? "none" : std::to_string(pair.ParentId)); text += "\n";
        text += "mtl0 = "; text += mtl0; text += "\n";
        text += "mtl1 = "; text += mtl1; text += "\n";
        text += "OwnProps = "; text += GameMtlPairPropsToText(pair.OwnProps); text += "\n";
        text += "\n[breaking]\n";
        text += "BreakingSounds = "; text += pair.Breaking; text += "\n";
        text += "\n[step]\n";
        text += "StepSounds = "; text += pair.Step; text += "\n";
        text += "\n[collide]\n";
        text += "CollideSounds = "; text += pair.CollideSounds; text += "\n";
        text += "CollideParticles = "; text += pair.CollideParticles; text += "\n";
        text += "CollideMarks = "; text += pair.CollideMarks; text += "\n";
        if (pair.HasUnk1 || pair.HasUnk2)
        {
            text += "\n[unk]\n";
            if (pair.HasUnk1)
            {
                text += "unk_1 = "; text += std::to_string(pair.Unk1); text += "\n";
            }
            if (pair.HasUnk2)
            {
                text += "unk_2 = "; text += pair.Unk2; text += "\n";
            }
        }
        UString path = L"MATERIAL_PAIRS\\";
        std::wstring idW = std::to_wstring((unsigned long long)pair.Id);
        path += idW.c_str();
        path += L".ltx";
        AddTextItemFromByteRange(items, path, text, file, pairs[i].RawOffset, pairs[i].RawSize);
    }
    return true;
}

static bool TryReadGameMtlMaterialId(const std::vector<Byte> &data, UInt32 &id)
{
    std::vector<CChunk> chunks;
    if (!ParseChunks(data, 0, data.size(), chunks))
        return false;
    const CChunk *c = FindChunkById(chunks, 0x1000);
    if (!c || c->Size < 4)
        return false;
    id = ReadLE32(&data[(size_t)c->DataOffset]);
    return true;
}

static bool TryReadGameMtlMaterialName(const std::vector<Byte> &data, std::string &name)
{
    name.clear();
    std::vector<CChunk> chunks;
    if (!ParseChunks(data, 0, data.size(), chunks))
        return false;
    const CChunk *c = FindChunkById(chunks, 0x1000);
    if (!c || c->Size < 4)
        return false;
    UInt64 pos = c->DataOffset + 4;
    const UInt64 end = c->DataOffset + c->Size;
    return ReadCStringAdv(data, pos, end, name) && !name.empty();
}

static bool TryReadGameMtlPairId(const std::vector<Byte> &data, UInt32 &id)
{
    std::vector<CChunk> chunks;
    if (!ParseChunks(data, 0, data.size(), chunks))
        return false;
    const CChunk *c = FindChunkById(chunks, 0x1000);
    if (!c || c->Size < 12)
        return false;
    id = ReadLE32(&data[(size_t)c->DataOffset + 8]);
    return true;
}

static bool BuildGameMtlFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    bool hasVersion = false;
    bool hasAutoinc = false;
    std::vector<Byte> version;
    std::vector<Byte> autoinc;
    std::vector<const std::vector<Byte> *> materials;
    std::vector<const std::vector<Byte> *> pairs;
    UInt32 maxMaterialId = 0;
    UInt32 maxPairId = 0;
    bool hasMaterialIds = false;
    bool hasPairIds = false;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "version.bin")
        {
            if (files[i].Data.size() != 2)
                return false;
            version = files[i].Data;
            hasVersion = true;
            continue;
        }
        if (lower == "autoinc.bin")
        {
            if (files[i].Data.size() != 8)
                return false;
            autoinc = files[i].Data;
            hasAutoinc = true;
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "MATERIALS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            CChunk chunk = { 0, 0, (UInt32)files[i].Data.size() };
            CGameMtlMaterial mat;
            if (!ParseGameMtlMaterialDef(files[i].Data, chunk, mat))
                return false;
            materials.push_back(&files[i].Data);
            if (!hasMaterialIds || mat.Id > maxMaterialId)
                maxMaterialId = mat.Id;
            hasMaterialIds = true;
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "MATERIAL_PAIRS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
        {
            CChunk chunk = { 0, 0, (UInt32)files[i].Data.size() };
            CGameMtlPair pair;
            if (!ParseGameMtlPairDef(files[i].Data, chunk, pair))
                return false;
            pairs.push_back(&files[i].Data);
            if (!hasPairIds || pair.Id > maxPairId)
                maxPairId = pair.Id;
            hasPairIds = true;
            continue;
        }
    }
    if (materials.empty() && pairs.empty())
        return false;
    if (!hasVersion)
    {
        version.clear();
        WriteLE16(version, 1);
    }
    if (!hasAutoinc)
    {
        autoinc.clear();
        WriteLE32(autoinc, hasMaterialIds ? (maxMaterialId + 1) : (UInt32)materials.size());
        WriteLE32(autoinc, hasPairIds ? (maxPairId + 1) : (UInt32)pairs.size());
    }
    std::vector<Byte> materialsChunk;
    for (size_t i = 0; i < materials.size(); ++i)
        if (!AppendChunk(materialsChunk, (UInt32)i, *materials[i]))
            return false;
    std::vector<Byte> pairsChunk;
    for (size_t i = 0; i < pairs.size(); ++i)
        if (!AppendChunk(pairsChunk, (UInt32)i, *pairs[i]))
            return false;
    if (!AppendChunk(out, 0x1000, version))
        return false;
    if (!AppendChunk(out, 0x1001, autoinc))
        return false;
    if (!AppendChunk(out, 0x1002, materialsChunk))
        return false;
    if (!AppendChunk(out, 0x1003, pairsChunk))
        return false;
    return true;
}

static bool BuildGameMtlMaterialEntryFromLtx(const CUpdateEntry &file,
    std::vector<Byte> &out,
    UInt32 &idOut,
    std::string &nameOut,
    std::string &sourceNameOut)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    static const CNamedFlag kFlags[] =
    {
        { "MF_BREAKABLE", 0x1 },
        { "MF_UNK_0x2", 0x2 },
        { "MF_BOUNCEABLE", 0x4 },
        { "MF_SKIDMARK", 0x8 },
        { "MF_BLOODMARK", 0x10 },
        { "MF_CLIMABLE", 0x20 },
        { "MF_UNK_0x40", 0x40 },
        { "MF_PASSABLE", 0x80 },
        { "MF_DYNAMIC", 0x100 },
        { "MF_LIQUID", 0x200 },
        { "MF_SUPPRESS_SHADOW", 0x400 },
        { "MF_SUPPRESS_WALLMARKS", 0x800 },
        { "MF_ACTOR_OBSTACLE", 0x1000 },
        { "MF_BULLET_NO_RICOSHET", 0x2000 },
        { "MF_INJURIOUS", 0x10000000 },
        { "MF_SHOOTABLE", 0x20000000 },
        { "MF_TRANSPARENT", 0x40000000 },
        { "MF_SLOW_DOWN", 0x80000000 }
    };
    std::string value;
    if (!TryGetValueNoCase(doc, "general", "id", value) || !TryParseUInt32Text(value, idOut))
        return false;
    sourceNameOut.clear();
    (void)TryGetValueNoCase(doc, "general", "name", sourceNameOut);
    nameOut = GetRelativePathWithoutExtAscii(file.Path, "MATERIALS\\");
    std::string desc;
    (void)TryGetValueNoCase(doc, "general", "description", desc);
    UInt32 flags = 0;
    if (TryGetValueNoCase(doc, "flags", "flags", value))
    {
        if (!ParseNamedFlagsCsv(value, kFlags, sizeof(kFlags) / sizeof(kFlags[0]), flags))
            return false;
    }
    static const char *kPhysKeys[5] =
    {
        "fPHFriction", "fPHDamping", "fPHSpring", "fPHBounceStartVelocity", "fPHBouncing"
    };
    float phys[5] = {};
    for (unsigned i = 0; i < 5; ++i)
    {
        if (!TryGetValueNoCase(doc, "physics", kPhysKeys[i], value) || !TryParseFloatText(value, phys[i]))
            return false;
    }
    static const char *kFactorKeys[4] =
    {
        "fShootFactor", "fBounceDamageFactor", "fVisTransparencyFactor", "fSndOcclusionFactor"
    };
    float factors[4] = {};
    for (unsigned i = 0; i < 4; ++i)
    {
        if (!TryGetValueNoCase(doc, "factors", kFactorKeys[i], value) || !TryParseFloatText(value, factors[i]))
            return false;
    }
    bool hasShooting = TryGetValueNoCase(doc, "factors", "fShootingMP", value);
    float shooting = 0;
    if (hasShooting && !TryParseFloatText(value, shooting))
        return false;
    bool hasFlotation = TryGetValueNoCase(doc, "factors", "fFlotationFactor", value);
    float flotation = 0;
    if (hasFlotation && !TryParseFloatText(value, flotation))
        return false;
    bool hasInjury = TryGetValueNoCase(doc, "factors", "fInjuriousSpeed", value);
    float injury = 0;
    if (hasInjury && !TryParseFloatText(value, injury))
        return false;
    bool hasDensity = TryGetValueNoCase(doc, "factors", "fDensityFactor", value);
    float density = 0;
    if (hasDensity && !TryParseFloatText(value, density))
        return false;
    out.clear();
    std::vector<Byte> chunk;
    WriteLE32(chunk, idOut);
    AppendCString(chunk, nameOut);
    if (!AppendChunk(out, 0x1000, chunk))
        return false;
    chunk.clear();
    WriteLE32(chunk, flags);
    if (!AppendChunk(out, 0x1001, chunk))
        return false;
    chunk.clear();
    for (unsigned i = 0; i < 5; ++i)
        WriteLEFloat(chunk, phys[i]);
    if (!AppendChunk(out, 0x1002, chunk))
        return false;
    chunk.clear();
    for (unsigned i = 0; i < 4; ++i)
        WriteLEFloat(chunk, factors[i]);
    if (!AppendChunk(out, 0x1003, chunk))
        return false;
    if (hasFlotation)
    {
        chunk.clear();
        WriteLEFloat(chunk, flotation);
        if (!AppendChunk(out, 0x1004, chunk))
            return false;
    }
    if (!desc.empty())
    {
        chunk.clear();
        AppendCString(chunk, desc);
        if (!AppendChunk(out, 0x1005, chunk))
            return false;
    }
    if (hasInjury)
    {
        chunk.clear();
        WriteLEFloat(chunk, injury);
        if (!AppendChunk(out, 0x1006, chunk))
            return false;
    }
    if (hasDensity)
    {
        chunk.clear();
        WriteLEFloat(chunk, density);
        if (!AppendChunk(out, 0x1007, chunk))
            return false;
    }
    if (hasShooting)
    {
        chunk.clear();
        WriteLEFloat(chunk, shooting);
        if (!AppendChunk(out, 0x1008, chunk))
            return false;
    }
    return true;
}

static bool ResolveGameMtlRef(const std::string &value, const std::map<std::string, UInt32> &idsByName, UInt32 &idOut)
{
    if (TryParseUInt32Text(value, idOut))
        return true;
    std::map<std::string, UInt32>::const_iterator it = idsByName.find(ToLowerAscii(value));
    if (it == idsByName.end())
        return false;
    idOut = it->second;
    return true;
}

static bool BuildGameMtlPairEntryFromLtx(const CUpdateEntry &file,
    const std::map<std::string, UInt32> &idsByName,
    std::vector<Byte> &out,
    UInt32 &idOut)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    static const CNamedFlag kFlags[] =
    {
        { "MPF_BREAKING_SOUNDS", 0x2 },
        { "MPF_STEP_SOUNDS", 0x4 },
        { "MPF_COLLIDE_SOUNDS", 0x10 },
        { "MPF_COLLIDE_PARTICLES", 0x20 },
        { "MPF_COLLIDE_MARKS", 0x40 }
    };
    std::string value;
    if (!TryGetValueNoCase(doc, "general", "id", value) || !TryParseUInt32Text(value, idOut))
        return false;
    UInt32 parentId = 0xFFFFFFFF;
    if (TryGetValueNoCase(doc, "general", "parent_id", value))
    {
        if (!EqualsNoCaseAscii(value, "none") && !TryParseUInt32Text(value, parentId))
            return false;
    }
    UInt32 mtl0 = 0;
    UInt32 mtl1 = 0;
    if (!TryGetValueNoCase(doc, "general", "mtl0", value) || !ResolveGameMtlRef(value, idsByName, mtl0))
        return false;
    if (!TryGetValueNoCase(doc, "general", "mtl1", value) || !ResolveGameMtlRef(value, idsByName, mtl1))
        return false;
    UInt32 ownProps = 0;
    if (TryGetValueNoCase(doc, "general", "OwnProps", value))
    {
        if (EqualsNoCaseAscii(value, "none"))
            ownProps = 0xFFFFFFFF;
        else if (!EqualsNoCaseAscii(value, "all"))
        {
            if (!ParseNamedFlagsCsv(value, kFlags, sizeof(kFlags) / sizeof(kFlags[0]), ownProps))
                return false;
        }
    }
    std::string breaking;
    std::string step;
    std::string collideSounds;
    std::string collideParticles;
    std::string collideMarks;
    (void)TryGetValueNoCase(doc, "breaking", "BreakingSounds", breaking);
    (void)TryGetValueNoCase(doc, "step", "StepSounds", step);
    (void)TryGetValueNoCase(doc, "collide", "CollideSounds", collideSounds);
    (void)TryGetValueNoCase(doc, "collide", "CollideParticles", collideParticles);
    (void)TryGetValueNoCase(doc, "collide", "CollideMarks", collideMarks);
    bool hasUnk1 = TryGetValueNoCase(doc, "unk", "unk_1", value);
    UInt32 unk1 = 0;
    if (hasUnk1 && !TryParseUInt32Text(value, unk1))
        return false;
    std::string unk2;
    const bool hasUnk2 = TryGetValueNoCase(doc, "unk", "unk_2", unk2);
    out.clear();
    std::vector<Byte> chunk;
    WriteLE32(chunk, mtl0);
    WriteLE32(chunk, mtl1);
    WriteLE32(chunk, idOut);
    WriteLE32(chunk, parentId);
    WriteLE32(chunk, ownProps);
    if (!AppendChunk(out, 0x1000, chunk))
        return false;
    if (hasUnk1)
    {
        chunk.clear();
        WriteLE32(chunk, unk1);
        if (!AppendChunk(out, 0x1001, chunk))
            return false;
    }
    if (!breaking.empty())
    {
        chunk.clear();
        AppendCString(chunk, breaking);
        if (!AppendChunk(out, 0x1002, chunk))
            return false;
    }
    if (!step.empty())
    {
        chunk.clear();
        AppendCString(chunk, step);
        if (!AppendChunk(out, 0x1003, chunk))
            return false;
    }
    if (hasUnk2)
    {
        chunk.clear();
        AppendCString(chunk, unk2);
        if (!AppendChunk(out, 0x1004, chunk))
            return false;
    }
    chunk.clear();
    AppendCString(chunk, collideSounds);
    AppendCString(chunk, collideParticles);
    AppendCString(chunk, collideMarks);
    if (!AppendChunk(out, 0x1005, chunk))
        return false;
    return true;
}

static bool BuildGameMtlFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    std::vector<CUpdateEntry> binFiles;
    std::map<std::string, UInt32> idsByName;
    std::vector<CUpdateEntry> pairLtxFiles;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "version.bin" || lower == "autoinc.bin"
            || (StartsWithNoCaseAscii(files[i].Path, "MATERIALS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin"))
            || (StartsWithNoCaseAscii(files[i].Path, "MATERIAL_PAIRS\\") && EndsWithNoCaseAscii(files[i].Path, ".bin")))
        {
            binFiles.push_back(files[i]);
            continue;
        }
        if (lower == "game_materials.ltx")
        {
            CLtxDocument doc;
            if (!ParseLtxDocument(files[i].Data, doc))
                return false;
            std::string value;
            if (TryGetValueNoCase(doc, "general", "version", value))
            {
                UInt16 version = 0;
                if (!TryParseUInt16Text(value, version))
                    return false;
                CUpdateEntry entry;
                entry.Path = "VERSION.bin";
                WriteLE16(entry.Data, version);
                binFiles.push_back(entry);
            }
            bool hasMaterialIndex = TryGetValueNoCase(doc, "general", "material_index", value);
            UInt32 materialIndex = 0;
            if (hasMaterialIndex && !TryParseUInt32Text(value, materialIndex))
                return false;
            bool hasPairIndex = TryGetValueNoCase(doc, "general", "material_pair_index", value);
            UInt32 pairIndex = 0;
            if (hasPairIndex && !TryParseUInt32Text(value, pairIndex))
                return false;
            if (hasMaterialIndex || hasPairIndex)
            {
                CUpdateEntry entry;
                entry.Path = "AUTOINC.bin";
                WriteLE32(entry.Data, hasMaterialIndex ? materialIndex : 0);
                WriteLE32(entry.Data, hasPairIndex ? pairIndex : 0);
                binFiles.push_back(entry);
            }
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "MATERIALS\\") && EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CUpdateEntry entry;
            UInt32 id = 0;
            std::string name;
            std::string sourceName;
            if (!BuildGameMtlMaterialEntryFromLtx(files[i], entry.Data, id, name, sourceName))
                return false;
            entry.Path = "MATERIALS\\" + GetRelativePathWithoutExtAscii(files[i].Path, "MATERIALS\\") + ".bin";
            binFiles.push_back(entry);
            idsByName[ToLowerAscii(name)] = id;
            if (!sourceName.empty())
                idsByName[ToLowerAscii(sourceName)] = id;
            continue;
        }
        if (StartsWithNoCaseAscii(files[i].Path, "MATERIAL_PAIRS\\") && EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            pairLtxFiles.push_back(files[i]);
            continue;
        }
    }
    for (size_t i = 0; i < pairLtxFiles.size(); ++i)
    {
        CUpdateEntry entry;
        UInt32 id = 0;
        if (!BuildGameMtlPairEntryFromLtx(pairLtxFiles[i], idsByName, entry.Data, id))
            return false;
        entry.Path = "MATERIAL_PAIRS\\" + std::to_string((unsigned long long)id) + ".bin";
        binFiles.push_back(entry);
    }
    return BuildGameMtlFromBin(binFiles, out);
}

struct CParticleGroupEffect
{
    std::string EffectName;
    std::string OnPlay;
    std::string OnBirth;
    std::string OnDead;
    float Time0 = 0;
    float Time1 = 0;
    UInt32 Flags = 0;
};

struct CParticleGroupLtx
{
    UInt16 Version = 0;
    std::string Name;
    UInt32 Flags = 0;
    bool HasTimeLimit = false;
    float TimeLimit = 0;
    bool HasDescription = false;
    std::string Creator;
    std::string Editor;
    UInt32 CreateTime = 0;
    UInt32 EditTime = 0;
    bool OldEffects = false;
    std::vector<CParticleGroupEffect> Effects;
};

static bool ParseParticleNamedChunk(const std::vector<Byte> &file, const CChunk &chunk, std::string &name)
{
    std::vector<CChunk> sub;
    if (!ParseChunks(file, chunk.DataOffset, chunk.Size, sub))
        return false;
    const CChunk *nameChunk = FindChunkById(sub, 2);
    if (!nameChunk)
        return false;
    return ParseSingleCStringChunk(file, *nameChunk, name);
}

static bool ParseParticleGroupEffectsChunk(const std::vector<Byte> &file,
    const CChunk &chunk,
    bool oldFormat,
    std::vector<CParticleGroupEffect> &effects)
{
    effects.clear();
    UInt64 pos = chunk.DataOffset;
    const UInt64 end = chunk.DataOffset + chunk.Size;
    if (end - pos < 4)
        return false;
    const UInt32 count = ReadLE32(&file[(size_t)pos]);
    pos += 4;
    effects.reserve(count);
    for (UInt32 i = 0; i < count; ++i)
    {
        CParticleGroupEffect effect;
        if (!ReadCStringAdv(file, pos, end, effect.EffectName)
            || !ReadCStringAdv(file, pos, end, effect.OnPlay))
            return false;
        if (!oldFormat)
        {
            if (!ReadCStringAdv(file, pos, end, effect.OnBirth)
                || !ReadCStringAdv(file, pos, end, effect.OnDead))
                return false;
        }
        if (end - pos < 12)
            return false;
        effect.Time0 = ReadLEFloat(&file[(size_t)pos]);
        pos += 4;
        effect.Time1 = ReadLEFloat(&file[(size_t)pos]);
        pos += 4;
        effect.Flags = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        effects.push_back(effect);
    }
    return pos == end;
}

static bool ParseParticleGroupLtx(const std::vector<Byte> &file, const CChunk &chunk, CParticleGroupLtx &group)
{
    group = CParticleGroupLtx();
    std::vector<CChunk> sub;
    if (!ParseChunks(file, chunk.DataOffset, chunk.Size, sub))
        return false;
    bool hasVersion = false;
    bool hasName = false;
    for (size_t i = 0; i < sub.size(); ++i)
    {
        const CChunk &sc = sub[i];
        switch (sc.Id)
        {
            case 1:
                if (sc.Size != 2)
                    return false;
                group.Version = ReadLE16(&file[(size_t)sc.DataOffset]);
                hasVersion = true;
                break;
            case 2:
                if (!ParseSingleCStringChunk(file, sc, group.Name))
                    return false;
                hasName = true;
                break;
            case 3:
                if (sc.Size != 4)
                    return false;
                group.Flags = ReadLE32(&file[(size_t)sc.DataOffset]);
                break;
            case 4:
                group.OldEffects = false;
                if (!ParseParticleGroupEffectsChunk(file, sc, false, group.Effects))
                    return false;
                break;
            case 5:
                if (sc.Size != 4)
                    return false;
                group.HasTimeLimit = true;
                group.TimeLimit = ReadLEFloat(&file[(size_t)sc.DataOffset]);
                break;
            case 6:
            {
                UInt64 pos = sc.DataOffset;
                const UInt64 end = sc.DataOffset + sc.Size;
                if (!ReadCStringAdv(file, pos, end, group.Creator)
                    || !ReadCStringAdv(file, pos, end, group.Editor))
                    return false;
                if (end - pos < 8)
                    return false;
                group.CreateTime = ReadLE32(&file[(size_t)pos]);
                pos += 4;
                group.EditTime = ReadLE32(&file[(size_t)pos]);
                pos += 4;
                if (pos != end)
                    return false;
                group.HasDescription = true;
                break;
            }
            case 7:
                group.OldEffects = true;
                if (!ParseParticleGroupEffectsChunk(file, sc, true, group.Effects))
                    return false;
                break;
            default:
                return false;
        }
    }
    return hasVersion && hasName;
}

static bool ParseParticles(const std::vector<Byte> &file,
    const std::vector<CChunk> &top,
    bool binMode,
    CObjectVector<CItem> &items)
{
    const CChunk *v = FindChunkById(top, 1);
    const CChunk *firstgen = FindChunkById(top, 2);
    const CChunk *effects = FindChunkById(top, 3);
    const CChunk *groups = FindChunkById(top, 4);
    if (!v || v->Size < 2)
        return false;
    const UInt16 version = ReadLE16(&file[(size_t)v->DataOffset]);
    if (version != 1)
        return false;
    std::vector<CChunk> effectChunks;
    if (effects)
    {
        if (!ParseChunks(file, effects->DataOffset, effects->Size, effectChunks))
            return false;
    }
    std::vector<CChunk> groupChunks;
    if (groups)
    {
        if (!ParseChunks(file, groups->DataOffset, groups->Size, groupChunks))
            return false;
    }
    std::string summary;
    summary += "[general]\n";
    summary += "version = "; summary += std::to_string(version); summary += "\n";
    summary += "effects_count = "; summary += std::to_string(effectChunks.size()); summary += "\n";
    summary += "groups_count = "; summary += std::to_string(groupChunks.size()); summary += "\n";
    AddTextItem(items, L"particles.ltx", summary);
    if (firstgen)
    {
        if (firstgen->Size < 4)
            return false;
        UInt64 pos = firstgen->DataOffset;
        const UInt64 end = firstgen->DataOffset + firstgen->Size;
        const UInt32 count = ReadLE32(&file[(size_t)pos]);
        pos += 4;
        if ((UInt64)count * 0x248ULL > end - pos)
            return false;
        for (UInt32 i = 0; i < count; ++i)
        {
            std::string nameA = ReadFixedCString(file, pos, 0x248);
            UString name = PathFromAnsi(nameA, L"firstgen");
            if (name.IsEmpty())
                name = MakeIndexedName(L"firstgen_", i);
            NormalizePath(name);
            UString path = L"firstgen\\";
            path += name;
            path += L".fg";
            AddRawItem(items, file, path, pos, 0x248);
            pos += 0x248;
        }
    }
    for (size_t i = 0; i < effectChunks.size(); ++i)
    {
        std::string nameA;
        if (!ParseParticleNamedChunk(file, effectChunks[i], nameA))
            return false;
        UString name = PathFromAnsi(nameA, L"effect");
        if (name.IsEmpty())
            name = MakeIndexedName(L"effect_", i);
        NormalizePath(name);
        UString path = name;
        path += L".pe";
        AddRawItem(items, file, path, effectChunks[i].DataOffset, effectChunks[i].Size);
    }
    for (size_t i = 0; i < groupChunks.size(); ++i)
    {
        std::string nameA;
        if (!ParseParticleNamedChunk(file, groupChunks[i], nameA))
            return false;
        UString name = PathFromAnsi(nameA, L"group");
        if (name.IsEmpty())
            name = MakeIndexedName(L"group_", i);
        NormalizePath(name);
        if (binMode)
        {
            UString path = name;
            path += L".pg";
            AddRawItem(items, file, path, groupChunks[i].DataOffset, groupChunks[i].Size);
            continue;
        }
        CParticleGroupLtx group;
        if (!ParseParticleGroupLtx(file, groupChunks[i], group))
        {
            UString fallback = name;
            fallback += L".pg";
            AddRawItem(items, file, fallback, groupChunks[i].DataOffset, groupChunks[i].Size);
            continue;
        }
        std::string text;
        text += "[general]\n";
        text += "version = "; text += std::to_string(group.Version); text += "\n";
        UInt32 serviceFlags = 0;
        if (group.OldEffects)
            serviceFlags |= 0x1;
        if (group.HasDescription)
            serviceFlags |= 0x2;
        text += "service_flags = "; text += std::to_string(serviceFlags); text += "\n";
        text += "name = "; text += group.Name; text += "\n";
        text += "flags = "; text += std::to_string(group.Flags); text += "\n";
        if (group.HasTimeLimit)
        {
            text += "timelimit = "; text += FormatFloat(group.TimeLimit); text += "\n";
        }
        if (group.HasDescription)
        {
            text += "creator = "; text += group.Creator; text += "\n";
            text += "editor = "; text += group.Editor; text += "\n";
            text += "create_time = "; text += std::to_string(group.CreateTime); text += "\n";
            text += "edit_time = "; text += std::to_string(group.EditTime); text += "\n";
        }
        text += "\n[effects]\n";
        text += "effects_count = "; text += std::to_string(group.Effects.size()); text += "\n";
        for (size_t e = 0; e < group.Effects.size(); ++e)
        {
            const CParticleGroupEffect &ef = group.Effects[e];
            text += std::to_string(e); text += ":effect_name = "; text += ef.EffectName; text += "\n";
            text += std::to_string(e); text += ":on_play = "; text += ef.OnPlay; text += "\n";
            if (!group.OldEffects)
            {
                text += std::to_string(e); text += ":on_birth = "; text += ef.OnBirth; text += "\n";
                text += std::to_string(e); text += ":on_dead = "; text += ef.OnDead; text += "\n";
            }
            text += std::to_string(e); text += ":begin_time = "; text += FormatFloat(ef.Time0); text += "\n";
            text += std::to_string(e); text += ":end_time = "; text += FormatFloat(ef.Time1); text += "\n";
            text += std::to_string(e); text += ":flags = "; text += std::to_string(ef.Flags); text += "\n\n";
        }
        UString outPath = name;
        outPath += L"_group.ltx";
        AddTextItemFromByteRange(items, outPath, text, file, groupChunks[i].DataOffset, groupChunks[i].Size);
    }
    return true;
}

// Keep raw particle payloads close to what the engine actually expects to read
static bool TryValidateParticleEffectEntry(const std::vector<Byte> &data)
{
    std::vector<CChunk> sub;
    if (!ParseChunks(data, 0, data.size(), sub))
        return false;
    const CChunk *versionChunk = FindChunkById(sub, 1);
    const CChunk *nameChunk = FindChunkById(sub, 2);
    const CChunk *effectDataChunk = FindChunkById(sub, 3);
    const CChunk *actionListChunk = FindChunkById(sub, 4);
    if (!versionChunk || !nameChunk || !effectDataChunk || !actionListChunk)
        return false;
    if (versionChunk->Size != 2 || ReadLE16(&data[(size_t)versionChunk->DataOffset]) != 1)
        return false;
    std::string nameA;
    if (!ParseSingleCStringChunk(data, *nameChunk, nameA))
        return false;
    if (effectDataChunk->Size != 4 || actionListChunk->Size == 0)
        return false;

    UInt32 flags = 0;
    const CChunk *flagsChunk = FindChunkById(sub, 5);
    if (flagsChunk && flagsChunk->Size != 0)
    {
        if (flagsChunk->Size != 4)
            return false;
        flags = ReadLE32(&data[(size_t)flagsChunk->DataOffset]);
    }

    const CChunk *spriteChunk = FindChunkById(sub, 7);
    if (spriteChunk && spriteChunk->Size != 0)
    {
        UInt64 pos = spriteChunk->DataOffset;
        const UInt64 end = spriteChunk->DataOffset + spriteChunk->Size;
        std::string shaderName;
        std::string textureName;
        if (!ReadCStringAdv(data, pos, end, shaderName)
            || !ReadCStringAdv(data, pos, end, textureName)
            || pos != end)
            return false;
    }
    if ((flags & (1U << 0)) != 0 && (!spriteChunk || spriteChunk->Size == 0))
        return false;

    const CChunk *frameChunk = FindChunkById(sub, 6);
    if (frameChunk && frameChunk->Size != 0 && frameChunk->Size != 28)
        return false;
    if ((flags & (1U << 10)) != 0 && (!frameChunk || frameChunk->Size != 28))
        return false;

    const CChunk *timeLimitChunk = FindChunkById(sub, 8);
    if (timeLimitChunk && timeLimitChunk->Size != 0 && timeLimitChunk->Size != 4)
        return false;
    if ((flags & (1U << 14)) != 0 && (!timeLimitChunk || timeLimitChunk->Size != 4))
        return false;

    const CChunk *collisionChunk = FindChunkById(sub, 0x21);
    if (collisionChunk && collisionChunk->Size != 0 && collisionChunk->Size != 12)
        return false;
    if ((flags & (1U << 16)) != 0 && (!collisionChunk || collisionChunk->Size != 12))
        return false;

    const CChunk *velocityScaleChunk = FindChunkById(sub, 0x22);
    if (velocityScaleChunk && velocityScaleChunk->Size != 0 && velocityScaleChunk->Size != 12)
        return false;
    if ((flags & (1U << 18)) != 0 && (!velocityScaleChunk || velocityScaleChunk->Size != 12))
        return false;

    const CChunk *alignToPathChunk = FindChunkById(sub, 0x25);
    if (alignToPathChunk && alignToPathChunk->Size != 0 && alignToPathChunk->Size != 12)
        return false;

    return true;
}

static bool TryValidateParticleGroupEntry(const std::vector<Byte> &data)
{
    std::vector<CChunk> sub;
    if (!ParseChunks(data, 0, data.size(), sub))
        return false;
    const CChunk *versionChunk = FindChunkById(sub, 1);
    const CChunk *nameChunk = FindChunkById(sub, 2);
    if (!versionChunk || !nameChunk)
        return false;
    if (versionChunk->Size != 2 || ReadLE16(&data[(size_t)versionChunk->DataOffset]) != 3)
        return false;
    std::string nameA;
    if (!ParseSingleCStringChunk(data, *nameChunk, nameA))
        return false;

    const CChunk *flagsChunk = FindChunkById(sub, 3);
    if (flagsChunk && flagsChunk->Size != 0 && flagsChunk->Size != 4)
        return false;

    const CChunk *timeLimitChunk = FindChunkById(sub, 5);
    if (timeLimitChunk && timeLimitChunk->Size != 0 && timeLimitChunk->Size != 4)
        return false;

    const CChunk *effectsChunk = FindChunkById(sub, 4);
    const CChunk *legacyEffectsChunk = FindChunkById(sub, 7);
    if (effectsChunk)
    {
        std::vector<CParticleGroupEffect> effects;
        if (!ParseParticleGroupEffectsChunk(data, *effectsChunk, false, effects))
            return false;
    }
    else if (legacyEffectsChunk)
    {
        std::vector<CParticleGroupEffect> effects;
        if (!ParseParticleGroupEffectsChunk(data, *legacyEffectsChunk, true, effects))
            return false;
    }
    else
    {
        // The engine requires either the current effects chunk or the legacy one.
        return false;
    }

    return true;
}

static bool TryReadParticleBinCanonicalPath(const std::string &pathA,
    const std::vector<Byte> &data,
    std::string &canonicalPath)
{
    canonicalPath.clear();
    const std::string lowerPath = ToLowerAscii(pathA);
    if (lowerPath == "particles.ltx")
    {
        canonicalPath = "particles.ltx";
        return true;
    }
    if (EndsWithNoCaseAscii(pathA, ".fg"))
    {
        if (data.size() != 0x248)
            return false;
        std::string nameA = ReadFixedCString(data, 0, 0x248);
        if (nameA.empty())
            return false;
        canonicalPath = "firstgen\\" + nameA + ".fg";
        NormalizePathA(canonicalPath);
        return !canonicalPath.empty();
    }
    if (EndsWithNoCaseAscii(pathA, ".pe") || EndsWithNoCaseAscii(pathA, ".pg"))
    {
        CChunk chunk;
        chunk.Id = 0;
        chunk.DataOffset = 0;
        chunk.Size = (UInt32)data.size();
        std::string nameA;
        if (!ParseParticleNamedChunk(data, chunk, nameA) || nameA.empty())
            return false;
        canonicalPath = nameA;
        canonicalPath += EndsWithNoCaseAscii(pathA, ".pe") ? ".pe" : ".pg";
        NormalizePathA(canonicalPath);
        return !canonicalPath.empty();
    }
    return false;
}

static bool TryParseParticlesVersion(const std::vector<Byte> &data, UInt16 &version)
{
    version = 1;
    if (data.empty())
        return false;
    std::string text((const char *)data.data(), data.size());
    const char *key = "version";
    size_t pos = text.find(key);
    if (pos == std::string::npos)
        return false;
    pos = text.find('=', pos);
    if (pos == std::string::npos)
        return false;
    ++pos;
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t'))
        ++pos;
    size_t end = pos;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9')
        ++end;
    if (end == pos)
        return false;
    const unsigned long value = strtoul(text.substr(pos, end - pos).c_str(), NULL, 10);
    if (value > 0xFFFF)
        return false;
    version = (UInt16)value;
    return true;
}

static bool BuildParticlesFromBin(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    out.clear();
    std::vector<const std::vector<Byte> *> firstgen;
    std::vector<const std::vector<Byte> *> effects;
    std::vector<const std::vector<Byte> *> groups;
    bool hasVersionText = false;
    UInt16 version = 1;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "particles.ltx")
        {
            UInt16 parsed;
            if (TryParseParticlesVersion(files[i].Data, parsed))
            {
                if (parsed != 1)
                    return false;
                version = parsed;
                hasVersionText = true;
            }
            continue;
        }
        std::string canonical;
        if (EndsWithNoCaseAscii(files[i].Path, ".fg"))
        {
            if (!TryReadParticleBinCanonicalPath(files[i].Path, files[i].Data, canonical)
                || lower != ToLowerAscii(canonical))
                return false;
            firstgen.push_back(&files[i].Data);
            continue;
        }
        if (EndsWithNoCaseAscii(files[i].Path, ".pe"))
        {
            if (!TryReadParticleBinCanonicalPath(files[i].Path, files[i].Data, canonical)
                || lower != ToLowerAscii(canonical)
                || !TryValidateParticleEffectEntry(files[i].Data))
                return false;
            effects.push_back(&files[i].Data);
            continue;
        }
        if (EndsWithNoCaseAscii(files[i].Path, ".pg"))
        {
            if (!TryReadParticleBinCanonicalPath(files[i].Path, files[i].Data, canonical)
                || lower != ToLowerAscii(canonical)
                || !TryValidateParticleGroupEntry(files[i].Data))
                return false;
            groups.push_back(&files[i].Data);
            continue;
        }
    }
    if (firstgen.empty() && effects.empty() && groups.empty())
        return false;
    std::vector<Byte> versionChunk;
    WriteLE16(versionChunk, version);
    if (!AppendChunk(out, 1, versionChunk))
        return false;
    if (!firstgen.empty())
    {
        std::vector<Byte> fgChunk;
        WriteLE32(fgChunk, (UInt32)firstgen.size());
        for (size_t i = 0; i < firstgen.size(); ++i)
            fgChunk.insert(fgChunk.end(), firstgen[i]->begin(), firstgen[i]->end());
        if (!AppendChunk(out, 2, fgChunk))
            return false;
    }
    {
        std::vector<Byte> effectsChunk;
        for (size_t i = 0; i < effects.size(); ++i)
            if (!AppendChunk(effectsChunk, (UInt32)i, *effects[i]))
                return false;
        if (!AppendChunk(out, 3, effectsChunk))
            return false;
    }
    {
        std::vector<Byte> groupsChunk;
        for (size_t i = 0; i < groups.size(); ++i)
            if (!AppendChunk(groupsChunk, (UInt32)i, *groups[i]))
                return false;
        if (!AppendChunk(out, 4, groupsChunk))
            return false;
    }
    (void)hasVersionText;
    return true;
}

static bool TryDeriveParticleGroupNameFromLtxPath(const std::string &pathA,
    const CLtxDocument &doc,
    std::string &name)
{
    name = GetPathWithoutExtAscii(pathA);
    if (EndsWithNoCaseAscii(name, "_group"))
    {
        name.erase(name.size() - 6);
    }
    else
    {
        std::string docName;
        // Keep the synthetic _group suffix stable when users rename extracted group files.
        if (TryGetValueNoCase(doc, "general", "name", docName) && !docName.empty())
        {
            NormalizePathA(docName);
            const std::string marker = docName + "_group";
            if (StartsWithNoCaseAscii(name, marker.c_str()))
                name = docName + name.substr(marker.size());
        }
    }
    NormalizePathA(name);
    return !name.empty();
}

static bool BuildParticleGroupEntryFromLtx(const CUpdateEntry &file, std::string &binPath, std::vector<Byte> &out)
{
    CLtxDocument doc;
    if (!ParseLtxDocument(file.Data, doc))
        return false;
    std::string value;
    UInt16 version = 0;
    if (!TryGetValueNoCase(doc, "general", "version", value) || !TryParseUInt16Text(value, version))
        return false;
    UInt32 serviceFlags = 0;
    if (TryGetValueNoCase(doc, "general", "service_flags", value) && !TryParseUInt32Text(value, serviceFlags))
        return false;
    std::string name;
    if (!TryDeriveParticleGroupNameFromLtxPath(file.Path, doc, name))
        return false;
    binPath = name + ".pg";
    UInt32 flags = 0;
    if (TryGetValueNoCase(doc, "general", "flags", value) && !TryParseUInt32Text(value, flags))
        return false;
    bool hasTimeLimit = TryGetValueNoCase(doc, "general", "timelimit", value);
    float timeLimit = 0;
    if (hasTimeLimit && !TryParseFloatText(value, timeLimit))
        return false;
    const bool oldEffects = (serviceFlags & 0x1) != 0;
    const bool hasDesc = (serviceFlags & 0x2) != 0;
    std::string creator;
    std::string editor;
    UInt32 createTime = 0;
    UInt32 editTime = 0;
    if (hasDesc)
    {
        if (!TryGetValueNoCase(doc, "general", "creator", creator))
            creator.clear();
        if (!TryGetValueNoCase(doc, "general", "editor", editor))
            editor.clear();
        if (TryGetValueNoCase(doc, "general", "create_time", value) && !TryParseUInt32Text(value, createTime))
            return false;
        if (TryGetValueNoCase(doc, "general", "edit_time", value) && !TryParseUInt32Text(value, editTime))
            return false;
    }
    UInt32 count = 0;
    if (!TryGetValueNoCase(doc, "effects", "effects_count", value) || !TryParseUInt32Text(value, count))
        return false;
    std::vector<Byte> effectsChunk;
    WriteLE32(effectsChunk, count);
    for (UInt32 i = 0; i < count; ++i)
    {
        std::string effectName;
        std::string onPlay;
        std::string onBirth;
        std::string onDead;
        float beginTime = 0;
        float endTime = 0;
        UInt32 effectFlags = 0;
        if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "effect_name", effectName))
            return false;
        if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "on_play", onPlay))
            return false;
        if (!oldEffects)
        {
            if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "on_birth", onBirth))
                return false;
            if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "on_dead", onDead))
                return false;
        }
        if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "begin_time", value) || !TryParseFloatText(value, beginTime))
            return false;
        if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "end_time", value) || !TryParseFloatText(value, endTime))
            return false;
        if (!TryGetIndexedValue(FindSectionNoCase(doc, "effects"), i, "flags", value) || !TryParseUInt32Text(value, effectFlags))
            return false;
        AppendCString(effectsChunk, effectName);
        AppendCString(effectsChunk, onPlay);
        if (!oldEffects)
        {
            AppendCString(effectsChunk, onBirth);
            AppendCString(effectsChunk, onDead);
        }
        WriteLEFloat(effectsChunk, beginTime);
        WriteLEFloat(effectsChunk, endTime);
        WriteLE32(effectsChunk, effectFlags);
    }
    out.clear();
    std::vector<Byte> chunk;
    WriteLE16(chunk, version);
    if (!AppendChunk(out, 1, chunk))
        return false;
    chunk.clear();
    AppendCString(chunk, name);
    if (!AppendChunk(out, 2, chunk))
        return false;
    chunk.clear();
    WriteLE32(chunk, flags);
    if (!AppendChunk(out, 3, chunk))
        return false;
    if (!AppendChunk(out, oldEffects ? 7 : 4, effectsChunk))
        return false;
    if (hasTimeLimit)
    {
        chunk.clear();
        WriteLEFloat(chunk, timeLimit);
        if (!AppendChunk(out, 5, chunk))
            return false;
    }
    if (hasDesc)
    {
        chunk.clear();
        AppendCString(chunk, creator);
        AppendCString(chunk, editor);
        WriteLE32(chunk, createTime);
        WriteLE32(chunk, editTime);
        if (!AppendChunk(out, 6, chunk))
            return false;
    }
    return true;
}

static bool BuildParticlesFromLtx(const std::vector<CUpdateEntry> &files, std::vector<Byte> &out)
{
    std::vector<CUpdateEntry> binFiles;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string lower = ToLowerAscii(files[i].Path);
        if (lower == "particles.ltx" || EndsWithNoCaseAscii(files[i].Path, ".fg")
            || EndsWithNoCaseAscii(files[i].Path, ".pe") || EndsWithNoCaseAscii(files[i].Path, ".pg"))
        {
            binFiles.push_back(files[i]);
            continue;
        }
        if (EndsWithNoCaseAscii(files[i].Path, ".ltx"))
        {
            CUpdateEntry entry;
            if (!BuildParticleGroupEntryFromLtx(files[i], entry.Path, entry.Data))
                return false;
            binFiles.push_back(entry);
        }
    }
    return BuildParticlesFromBin(binFiles, out);
}

HRESULT CHandler::Parse()
{
    _items.Clear();
    _formatName = "XR";
    _formatKind = EFormatKind::Unknown;
    if (!_stream)
        return E_FAIL;
    if (_phySize > (UInt64)SIZE_MAX)
        return E_FAIL;
    std::vector<Byte> file((size_t)_phySize);
    if (_phySize != 0)
    {
        RINOK(SeekAbs(_stream, 0));
        RINOK(ReadExact(_stream, file.data(), file.size()));
    }
    const bool binMode = (_mode == EMode::Bin);
    std::vector<CChunk> top;
    if (_phySize >= 8 && ParseChunks(file, 0, _phySize, top))
    {
        if (ParseShaders(file, top, binMode, _items))
        {
            _formatName = "XR shaders";
            _formatKind = EFormatKind::Shaders;
            return S_OK;
        }
        if (ParseGameMtl(file, top, binMode, _items))
        {
            _formatName = "XR gamemtl";
            _formatKind = EFormatKind::GameMtl;
            return S_OK;
        }
        if (ParseLanims(file, top, binMode, _items))
        {
            _formatName = "XR lanims";
            _formatKind = EFormatKind::Lanims;
            return S_OK;
        }
        if (ParseParticles(file, top, binMode, _items))
        {
            _formatName = "XR particles";
            _formatKind = EFormatKind::Particles;
            return S_OK;
        }
        if (ParseSoundEnvironment(file, top, binMode, _items))
        {
            _formatName = "XR senvironment";
            _formatKind = EFormatKind::SoundEnvironment;
            return S_OK;
        }
    }
    if (ParseShadersXrlc(file, binMode, _items))
    {
        _formatName = "XR shaders_xrlc";
        _formatKind = EFormatKind::ShadersXrlc;
        return S_OK;
    }
    return S_FALSE;
}

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 *, IArchiveOpenCallback *))
{
    COM_TRY_BEGIN
    RINOK(Close());
    if (!stream)
        return E_INVALIDARG;
    _stream = stream;
    RINOK(GetStreamSize(_stream, _phySize));
    return Parse();
    COM_TRY_END
}

Z7_COM7F_IMF(CHandler::Close())
{
    _stream.Release();
    _items.Clear();
    _phySize = 0;
    _formatKind = EFormatKind::Unknown;
    _formatName = "XR";
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetNumberOfItems(UInt32 *numItems))
{
    *numItems = (UInt32)_items.Size();
    return S_OK;
}

Z7_COM7F_IMF(CHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value))
{
    NWindows::NCOM::CPropVariant prop;
    if (index >= (UInt32)_items.Size())
        return E_INVALIDARG;
    const CItem &item = _items[(int)index];
    switch (propID)
    {
        case kpidPath:     prop = item.Path; break;
        case kpidIsDir:    prop = item.IsDir; break;
        case kpidSize:     if (!item.IsDir) prop = item.Size; break;
        case kpidPackSize: if (!item.IsDir) prop = item.PackSize; break;
        case kpidCRC:      if (!item.IsDir) prop = item.Crc; break;
        default: break;
    }
    prop.Detach(value);
    return S_OK;
}

Z7_COM7F_IMF(CHandler::Extract(const UInt32 *indices, UInt32 numItems, Int32 testMode, IArchiveExtractCallback *callback))
{
    COM_TRY_BEGIN
    if (!callback)
        return E_INVALIDARG;
    const bool allFiles = (numItems == (UInt32)(Int32)-1);
    UInt64 total = 0;
    if (allFiles)
    {
        for (unsigned i = 0; i < _items.Size(); ++i)
            if (!_items[i].IsDir)
                total += _items[i].Size;
    }
    else
    {
        for (UInt32 i = 0; i < numItems; ++i)
        {
            if (indices[i] >= (UInt32)_items.Size())
                return E_INVALIDARG;
            if (!_items[(int)indices[i]].IsDir)
                total += _items[(int)indices[i]].Size;
        }
    }
    RINOK(callback->SetTotal(total));
    UInt64 completed = 0;
    const UInt32 count = allFiles ? (UInt32)_items.Size() : numItems;
    for (UInt32 i = 0; i < count; ++i)
    {
        const UInt32 index = allFiles ? i : indices[i];
        if (index >= (UInt32)_items.Size())
            return E_INVALIDARG;
        const CItem &item = _items[(int)index];
        const Int32 askMode = testMode ? NArchive::NExtract::NAskMode::kTest : NArchive::NExtract::NAskMode::kExtract;
        CMyComPtr<ISequentialOutStream> outStream;
        RINOK(callback->GetStream(index, &outStream, askMode));
        if (item.IsDir)
        {
            RINOK(callback->SetOperationResult(NArchive::NExtract::NOperationResult::kOK));
            continue;
        }
        if (testMode)
        {
            completed += item.Size;
            RINOK(callback->SetCompleted(&completed));
            RINOK(callback->SetOperationResult(NArchive::NExtract::NOperationResult::kOK));
            continue;
        }
        if (!outStream)
        {
            completed += item.Size;
            RINOK(callback->SetCompleted(&completed));
            continue;
        }
        if (item.IsVirtual)
        {
            if (!item.Data.empty())
                RINOK(WriteAll(outStream, item.Data.data(), item.Data.size()));
            completed += item.Size;
            RINOK(callback->SetCompleted(&completed));
            RINOK(callback->SetOperationResult(NArchive::NExtract::NOperationResult::kOK));
            continue;
        }
        if (item.Offset + item.Size > _phySize)
            return E_FAIL;
        RINOK(SeekAbs(_stream, item.Offset));
        Byte buf[1 << 16];
        UInt64 remaining = item.Size;
        while (remaining != 0)
        {
            const size_t cur = (size_t)std::min<UInt64>(remaining, sizeof(buf));
            RINOK(ReadExact(_stream, buf, cur));
            RINOK(WriteAll(outStream, buf, cur));
            remaining -= cur;
            completed += cur;
            RINOK(callback->SetCompleted(&completed));
        }
        RINOK(callback->SetOperationResult(NArchive::NExtract::NOperationResult::kOK));
    }
    return S_OK;
    COM_TRY_END
}

Z7_COM7F_IMF(CHandler::GetArchiveProperty(PROPID propID, PROPVARIANT *value))
{
    NWindows::NCOM::CPropVariant prop;
    switch (propID)
    {
        case kpidPhySize: prop = _phySize; break;
        case kpidFormat: prop = _formatName.c_str(); break;
        case kpidMode: prop = (_mode == EMode::Ltx) ? "ltx" : "bin"; break;
        default: break;
    }
    prop.Detach(value);
    return S_OK;
}

Z7_COM7F_IMF(CHandler::SetProperties(const wchar_t * const *names, const PROPVARIANT *values, UInt32 numProps))
{
    COM_TRY_BEGIN
    for (UInt32 i = 0; i < numProps; ++i)
    {
        UString name = names[i];
        name.MakeLower_Ascii();
        const PROPVARIANT &val = values[i];
        if (name.IsEqualTo_Ascii_NoCase("xr_mode"))
        {
            if (val.vt != VT_BSTR || val.bstrVal == nullptr)
                return E_INVALIDARG;
            UString mode(val.bstrVal);
            mode.MakeLower_Ascii();
            if (mode.IsEqualTo_Ascii_NoCase("ltx"))
                _mode = EMode::Ltx;
            else if (mode.IsEqualTo_Ascii_NoCase("bin"))
                _mode = EMode::Bin;
            else
                return E_INVALIDARG;
            continue;
        }
        return E_INVALIDARG;
    }
    if (_stream)
        RINOK(Parse());
    return S_OK;
    COM_TRY_END
}

Z7_COM7F_IMF(CHandler::UpdateItems(ISequentialOutStream *outStream, UInt32 numItems, IArchiveUpdateCallback *updateCallback))
{
    COM_TRY_BEGIN
    if (!outStream || !updateCallback)
        return E_INVALIDARG;
    const bool binMode = (_mode == EMode::Bin);
    auto isSupportedBinRename = [&](const std::string &oldPathA) -> bool
    {
        switch (_formatKind)
        {
            case EFormatKind::Shaders:
                return StartsWithNoCaseAscii(oldPathA, "BLENDERS\\") && EndsWithNoCaseAscii(oldPathA, ".bin");
            case EFormatKind::ShadersXrlc:
                return StartsWithNoCaseAscii(oldPathA, "SHADERS_XRLC\\") && EndsWithNoCaseAscii(oldPathA, ".bin");
            default:
                return false;
        }
    };
    auto isSupportedNewBinItem = [&](const std::string &pathA, const std::vector<Byte> &data) -> bool
    {
        const std::string lowerPath = ToLowerAscii(pathA);
        switch (_formatKind)
        {
            case EFormatKind::Shaders:
                if (lowerPath == "constants.bin" || lowerPath == "matrices.bin")
                    return true;
                return StartsWithNoCaseAscii(pathA, "BLENDERS\\") && EndsWithNoCaseAscii(pathA, ".bin");
            case EFormatKind::ShadersXrlc:
                return StartsWithNoCaseAscii(pathA, "SHADERS_XRLC\\") && EndsWithNoCaseAscii(pathA, ".bin");
            case EFormatKind::SoundEnvironment:
            {
                if (!StartsWithNoCaseAscii(pathA, "SENVIRONMENT\\") || !EndsWithNoCaseAscii(pathA, ".bin"))
                    return false;
                std::string nameA;
                if (!TryReadSoundEnvironmentEntryName(data, nameA))
                    return false;
                std::string canonical = "SENVIRONMENT\\" + nameA + ".bin";
                NormalizePathA(canonical);
                return lowerPath == ToLowerAscii(canonical);
            }
            case EFormatKind::GameMtl:
            {
                if (lowerPath == "version.bin" || lowerPath == "autoinc.bin")
                    return true;
                if (StartsWithNoCaseAscii(pathA, "MATERIALS\\") && EndsWithNoCaseAscii(pathA, ".bin"))
                {
                    std::string nameA;
                    if (!TryReadGameMtlMaterialName(data, nameA))
                        return false;
                    std::string canonical = "MATERIALS\\" + nameA + ".bin";
                    NormalizePathA(canonical);
                    return lowerPath == ToLowerAscii(canonical);
                }
                if (StartsWithNoCaseAscii(pathA, "MATERIAL_PAIRS\\") && EndsWithNoCaseAscii(pathA, ".bin"))
                {
                    UInt32 id = 0;
                    if (!TryReadGameMtlPairId(data, id))
                        return false;
                    const std::string canonical = "MATERIAL_PAIRS\\" + std::to_string((unsigned long long)id) + ".bin";
                    return lowerPath == ToLowerAscii(canonical);
                }
                return false;
            }
            case EFormatKind::Lanims:
            {
                if (!StartsWithNoCaseAscii(pathA, "LANIMS\\") || !EndsWithNoCaseAscii(pathA, ".bin"))
                    return false;
                const std::string name = lowerPath.substr(7, lowerPath.size() - 11);
                if (!StartsWithNoCaseAscii(name, "item_"))
                    return false;
                const char *num = name.c_str() + 5;
                char *end = NULL;
                const long parsed = strtol(num, &end, 10);
                return end != num && *end == '\0' && parsed >= 0 && parsed <= INT_MAX;
            }
            case EFormatKind::Particles:
            {
                std::string canonical;
                if (!TryReadParticleBinCanonicalPath(pathA, data, canonical))
                    return false;
                return lowerPath == ToLowerAscii(canonical);
            }
            default:
                return true;
        }
    };
    auto isSupportedNewLtxItem = [&](const std::string &pathA, bool isDir) -> bool
    {
        const std::string lowerPath = ToLowerAscii(pathA);
        switch (_formatKind)
        {
            case EFormatKind::GameMtl:
                if (isDir)
                    return StartsWithNoCaseAscii(pathA, "MATERIALS\\") || StartsWithNoCaseAscii(pathA, "MATERIAL_PAIRS\\");
                if (lowerPath == "game_materials.ltx" || lowerPath == "version.bin" || lowerPath == "autoinc.bin")
                    return true;
                if ((StartsWithNoCaseAscii(pathA, "MATERIALS\\") || StartsWithNoCaseAscii(pathA, "MATERIAL_PAIRS\\"))
                    && (EndsWithNoCaseAscii(pathA, ".ltx") || EndsWithNoCaseAscii(pathA, ".bin")))
                    return true;
                return false;
            case EFormatKind::ShadersXrlc:
                if (isDir)
                    return StartsWithNoCaseAscii(pathA, "SHADERS_XRLC\\");
                if (lowerPath == "shaders_xrlc.ltx")
                    return true;
                return StartsWithNoCaseAscii(pathA, "SHADERS_XRLC\\") && EndsWithNoCaseAscii(pathA, ".bin");
            default:
                return true;
        }
    };
    bool hadShaderConstantsSection = false;
    bool hadShaderMatricesSection = false;
    std::vector<CUpdateEntry> files;
    std::map<std::string, size_t> lowerToIndex;
    // Synthetic control documents are generated views, so they cannot be renamed or removed in-place.
    std::vector<std::string> requiredSyntheticControls;
    for (unsigned i = 0; i < _items.Size(); ++i)
    {
        const CItem &item = _items[i];
        if (item.Path.IsEmpty())
            continue;
        std::string itemPath = PathToAnsi(item.Path);
        NormalizePathA(itemPath);
        if (itemPath.empty())
            continue;
        const std::string lowerItemPath = ToLowerAscii(itemPath);
        if (!item.IsDir && IsSyntheticControlPathLower(lowerItemPath))
            requiredSyntheticControls.push_back(lowerItemPath);
        if (!binMode && _formatKind == EFormatKind::Shaders)
        {
            if (lowerItemPath == "constants"
                || (!item.IsDir && StartsWithNoCaseAscii(itemPath, "CONSTANTS\\") && EndsWithNoCaseAscii(itemPath, ".ltx")))
                hadShaderConstantsSection = true;
            if (lowerItemPath == "matrices"
                || (!item.IsDir && StartsWithNoCaseAscii(itemPath, "MATRICES\\") && EndsWithNoCaseAscii(itemPath, ".ltx")))
                hadShaderMatricesSection = true;
        }
    }
    for (UInt32 i = 0; i < numItems; ++i)
    {
        Int32 newData = 0;
        Int32 newProps = 0;
        UInt32 indexInArc = (UInt32)-1;
        RINOK(updateCallback->GetUpdateItemInfo(i, &newData, &newProps, &indexInArc));
        UString path;
        bool isDir = false;
        if (newProps != 0)
        {
            {
                NWindows::NCOM::CPropVariant prop;
                RINOK(updateCallback->GetProperty(i, kpidPath, &prop));
                if (prop.vt == VT_BSTR && prop.bstrVal != nullptr)
                    path = prop.bstrVal;
                else if (prop.vt == VT_EMPTY)
                {
                    if (indexInArc >= (UInt32)_items.Size())
                        return E_INVALIDARG;
                    path = _items[(int)indexInArc].Path;
                }
                else
                    return E_INVALIDARG;
            }
            {
                NWindows::NCOM::CPropVariant prop;
                RINOK(updateCallback->GetProperty(i, kpidIsDir, &prop));
                if (prop.vt == VT_BOOL)
                    isDir = (prop.boolVal != VARIANT_FALSE);
                else if (prop.vt != VT_EMPTY)
                    return E_INVALIDARG;
            }
        }
        else
        {
            if (indexInArc >= (UInt32)_items.Size())
                return E_INVALIDARG;
            path = _items[(int)indexInArc].Path;
            isDir = _items[(int)indexInArc].IsDir;
        }
        NormalizePath(path);
        if (path.IsEmpty())
            continue;
        std::vector<Byte> data;
        std::vector<Byte> templateBytes;
        if (indexInArc < (UInt32)_items.Size())
            RINOK(GetItemSourceBytes(_items, _stream, _phySize, indexInArc, templateBytes));
        if (newData != 0)
        {
            CMyComPtr<ISequentialInStream> inStream;
            RINOK(updateCallback->GetStream(i, &inStream));
            if (inStream)
                RINOK(ReadAllFromSeqStream(inStream, data));
        }
        else
        {
            if (indexInArc >= (UInt32)_items.Size())
                return E_INVALIDARG;
            RINOK(GetItemBytes(_items, _stream, _phySize, indexInArc, data));
        }
        std::string pathA = PathToAnsi(path);
        NormalizePathA(pathA);
        if (pathA.empty())
            continue;
        const std::string lower = ToLowerAscii(pathA);
        if (binMode && indexInArc < (UInt32)_items.Size())
        {
            std::string oldPathA = PathToAnsi(_items[(int)indexInArc].Path);
            NormalizePathA(oldPathA);
            const std::string oldLower = ToLowerAscii(oldPathA);
            // Most bin-mode views derive their names from the embedded payload, not the archive path.
            if (!oldLower.empty() && oldLower != lower && !isSupportedBinRename(oldPathA))
                return E_INVALIDARG;
        }
        if (binMode && !isDir && newData != 0 && indexInArc >= (UInt32)_items.Size() && !isSupportedNewBinItem(pathA, data))
            return E_INVALIDARG;
        if (!binMode && newData != 0 && indexInArc >= (UInt32)_items.Size() && !isSupportedNewLtxItem(pathA, isDir))
            return E_INVALIDARG;
        std::map<std::string, size_t>::const_iterator it = lowerToIndex.find(lower);
        if (it == lowerToIndex.end())
        {
            CUpdateEntry entry;
            entry.IsDir = isDir;
            entry.Path = pathA;
            entry.Data.swap(data);
            entry.TemplateBytes.swap(templateBytes);
            lowerToIndex[lower] = files.size();
            files.push_back(entry);
        }
        else
        {
            files[it->second].IsDir = isDir;
            files[it->second].Path = pathA;
            files[it->second].Data.swap(data);
            files[it->second].TemplateBytes.swap(templateBytes);
        }
    }
    // Missing one here means the user tried to rename or delete a generated control view.
    for (size_t i = 0; i < requiredSyntheticControls.size(); ++i)
        if (lowerToIndex.find(requiredSyntheticControls[i]) == lowerToIndex.end())
            return E_INVALIDARG;
    if (!binMode)
    {
        if (_formatKind == EFormatKind::Shaders)
        {
            bool hasConstants = false;
            bool hasMatrices = false;
            for (size_t i = 0; i < files.size(); ++i)
            {
                const std::string lower = ToLowerAscii(files[i].Path);
                if (lower == "constants" || StartsWithNoCaseAscii(files[i].Path, "CONSTANTS\\"))
                    hasConstants = true;
                if (lower == "matrices" || StartsWithNoCaseAscii(files[i].Path, "MATRICES\\"))
                    hasMatrices = true;
            }
            if (hadShaderConstantsSection && !hasConstants)
            {
                CUpdateEntry entry;
                entry.IsDir = true;
                entry.Path = "CONSTANTS";
                lowerToIndex["constants"] = files.size();
                files.push_back(entry);
            }
            if (hadShaderMatricesSection && !hasMatrices)
            {
                CUpdateEntry entry;
                entry.IsDir = true;
                entry.Path = "MATRICES";
                lowerToIndex["matrices"] = files.size();
                files.push_back(entry);
            }
        }
    }
    if (files.empty())
        return E_INVALIDARG;
    // New archives have no parsed format state yet, so infer the target format from staged paths
    auto detectKind = [&]() -> EFormatKind
    {
        if (_formatKind != EFormatKind::Unknown)
            return _formatKind;
        bool hasShaders = false;
        bool hasShadersXrlc = false;
        bool hasLanims = false;
        bool hasParticles = false;
        bool hasSoundEnvironment = false;
        bool hasGameMtl = false;
        for (size_t i = 0; i < files.size(); ++i)
        {
            const std::string &pathA = files[i].Path;
            const std::string lower = ToLowerAscii(pathA);
            const bool isRootLtx = EndsWithNoCaseAscii(pathA, ".ltx") && pathA.find('\\') == std::string::npos;
            if (lower == "constants.bin" || lower == "matrices.bin"
                || StartsWithNoCaseAscii(pathA, "BLENDERS\\")
                || (StartsWithNoCaseAscii(pathA, "CONSTANTS\\") && EndsWithNoCaseAscii(pathA, ".ltx"))
                || (StartsWithNoCaseAscii(pathA, "MATRICES\\") && EndsWithNoCaseAscii(pathA, ".ltx")))
                hasShaders = true;
            if (StartsWithNoCaseAscii(pathA, "SHADERS_XRLC\\") || lower == "shaders_xrlc.ltx")
                hasShadersXrlc = true;
            bool looksLikeSoundEnvironmentLtx = false;
            if (isRootLtx)
            {
                const std::string lowerText = ToLowerAscii(std::string((const char *)files[i].Data.data(), files[i].Data.size()));
                looksLikeSoundEnvironmentLtx = lowerText.find("[environment]") != std::string::npos
                    || lowerText.find("room_rolloff_factor") != std::string::npos;
            }
            if (StartsWithNoCaseAscii(pathA, "LANIMS\\")
                || (isRootLtx && lower != "shaders_xrlc.ltx" && lower != "game_materials.ltx"
                    && lower != "particles.ltx" && !EndsWithNoCaseAscii(pathA, "_group.ltx") && !looksLikeSoundEnvironmentLtx))
                hasLanims = true;
            if (StartsWithNoCaseAscii(pathA, "SENVIRONMENT\\") || (isRootLtx && looksLikeSoundEnvironmentLtx))
                hasSoundEnvironment = true;
            if (StartsWithNoCaseAscii(pathA, "MATERIALS\\")
                || StartsWithNoCaseAscii(pathA, "MATERIAL_PAIRS\\")
                || lower == "version.bin"
                || lower == "autoinc.bin"
                || lower == "game_materials.ltx")
                hasGameMtl = true;
            if (EndsWithNoCaseAscii(pathA, ".pe")
                || EndsWithNoCaseAscii(pathA, ".pg")
                || EndsWithNoCaseAscii(pathA, ".fg")
                || lower == "particles.ltx"
                || EndsWithNoCaseAscii(pathA, "_group.ltx"))
                hasParticles = true;
        }
        if (hasShadersXrlc) return EFormatKind::ShadersXrlc;
        if (hasShaders) return EFormatKind::Shaders;
        if (hasGameMtl) return EFormatKind::GameMtl;
        if (hasLanims) return EFormatKind::Lanims;
        if (hasSoundEnvironment) return EFormatKind::SoundEnvironment;
        if (hasParticles) return EFormatKind::Particles;
        return EFormatKind::Unknown;
    };
    const EFormatKind kind = detectKind();
    if (kind == EFormatKind::Unknown)
        return E_INVALIDARG;
    std::vector<Byte> outData;
    bool ok = false;
    switch (kind)
    {
        case EFormatKind::Shaders: ok = binMode ? BuildShadersFromBin(files, outData) : BuildShadersFromLtx(files, outData); break;
        case EFormatKind::Lanims: ok = binMode ? BuildLanimsFromBin(files, outData) : BuildLanimsFromLtx(files, outData); break;
        case EFormatKind::Particles: ok = binMode ? BuildParticlesFromBin(files, outData) : BuildParticlesFromLtx(files, outData); break;
        case EFormatKind::SoundEnvironment: ok = binMode ? BuildSoundEnvironmentFromBin(files, outData) : BuildSoundEnvironmentFromLtx(files, outData); break;
        case EFormatKind::ShadersXrlc: ok = binMode ? BuildShadersXrlcFromBin(files, outData) : BuildShadersXrlcFromLtx(files, outData); break;
        case EFormatKind::GameMtl: ok = binMode ? BuildGameMtlFromBin(files, outData) : BuildGameMtlFromLtx(files, outData); break;
        default: break;
    }
    if (!ok)
        return E_INVALIDARG;
    if (!outData.empty())
        RINOK(WriteAll(outStream, outData.data(), outData.size()));
    return S_OK;
    COM_TRY_END
}

Z7_COM7F_IMF(CHandler::GetFileTimeType(UInt32 *type))
{
    *type = NFileTimeType::kNotDefined;
    return S_OK;
}

} // namespace NXr

} // namespace NArchive
