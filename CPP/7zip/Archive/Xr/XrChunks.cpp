// XrChunks.cpp

#include "StdAfx.h"

#include <string.h>

#include "CpuArch.h"

#include "XrChunks.h"

namespace NArchive {
namespace NXr {

bool ReadChunks(const Byte *p, size_t size, CRecordVector<CChunk> &chunks)
{
  chunks.Clear();
  size_t pos = 0;
  while (pos < size)
  {
    if (size - pos < kChunkHeaderSize)
      return false;
    CChunk chunk;
    chunk.Id = GetUi32(p + pos);
    chunk.Size = GetUi32(p + pos + 4);
    chunk.Offset = pos + kChunkHeaderSize;
    if (chunk.Size > size - chunk.Offset)
      return false;
    chunks.Add(chunk);
    pos = chunk.Offset + chunk.Size;
  }
  return true;
}

bool IsNumberedList(const CRecordVector<CChunk> &chunks)
{
  FOR_VECTOR (i, chunks)
    if (chunks[i].Id != i)
      return false;
  return true;
}

bool CByteReader::ReadUInt16(UInt16 &value)
{
  if (GetRemaining() < 2)
    return false;
  value = GetUi16(_p + _pos);
  _pos += 2;
  return true;
}

bool CByteReader::ReadUInt32(UInt32 &value)
{
  if (GetRemaining() < 4)
    return false;
  value = GetUi32(_p + _pos);
  _pos += 4;
  return true;
}

bool CByteReader::ReadFloat(float &value)
{
  UInt32 bits;
  if (!ReadUInt32(bits))
    return false;
  memcpy(&value, &bits, sizeof(value));
  return true;
}

bool CByteReader::ReadStringZ(AString &s)
{
  const Byte *start = _p + _pos;
  const Byte *end = (const Byte *)memchr(start, 0, GetRemaining());
  if (!end)
    return false;
  s.SetFrom((const char *)start, (unsigned)(end - start));
  _pos += (size_t)(end - start) + 1;
  return true;
}

void CByteWriter::WriteBytes(const void *data, size_t size)
{
  const Byte *p = (const Byte *)data;
  _buf.insert(_buf.end(), p, p + size);
}

void CByteWriter::WriteUInt16(UInt16 value)
{
  Byte b[2];
  SetUi16(b, value)
  WriteBytes(b, sizeof(b));
}

void CByteWriter::WriteUInt32(UInt32 value)
{
  Byte b[4];
  SetUi32(b, value)
  WriteBytes(b, sizeof(b));
}

void CByteWriter::WriteFloat(float value)
{
  UInt32 bits;
  memcpy(&bits, &value, sizeof(bits));
  WriteUInt32(bits);
}

void CByteWriter::WriteStringZ(const AString &s)
{
  WriteBytes(s.Ptr(), s.Len() + 1);
}

void CByteWriter::WriteChunk(UInt32 id, const Byte *data, size_t size)
{
  WriteUInt32(id);
  WriteUInt32((UInt32)size);
  WriteBytes(data, size);
}

} // namespace NXr
} // namespace NArchive
