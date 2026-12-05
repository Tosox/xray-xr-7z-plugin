// XrHandlerOut.cpp
// Writing side of the handler: properties and updating.

#include "StdAfx.h"

#include <algorithm>
#include <string>
#include <vector>

#include "Common/ComTry.h"
#include "Common/StringConvert.h"
#include "Windows/PropVariant.h"

#include "7zip/Common/StreamUtils.h"

#include "XrHandler.h"

namespace NArchive {
namespace NXr {

// The compression level: "x" with a value, or "x9" style.
static bool IsLevelProperty(const UString &name)
{
  if (name[0] != L'x')
    return false;
  for (unsigned i = 1; i < name.Len(); i++)
    if (name[i] < L'0' || name[i] > L'9')
      return false;
  return true;
}

// Properties that the 7-Zip GUI and command line send for every format.
static bool IsIgnoredProperty(const UString &name)
{
  return IsLevelProperty(name)
      || name.IsPrefixedBy_Ascii_NoCase("mt")
      || name.IsPrefixedBy_Ascii_NoCase("memuse")
      || name.IsPrefixedBy_Ascii_NoCase("tp")
      || name == L"m" || name == L"tm" || name == L"tc" || name == L"ta";
}

Z7_COM7F_IMF(CHandler::SetProperties(const wchar_t * const *names, const PROPVARIANT * /* values */,
    UInt32 numProps))
{
  COM_TRY_BEGIN
  for (UInt32 i = 0; i < numProps; i++)
  {
    UString name = names[i];
    name.MakeLower_Ascii();
    if (name.IsEmpty() || !IsIgnoredProperty(name))
      return E_INVALIDARG;
  }
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::GetFileTimeType(UInt32 *type))
{
  // The files store no times. 7-Zip before 22.00 fails an update on kNotDefined;
  // this is the value 7-Zip's own handlers use in that case.
  *type = GET_FileTimeType_NotDefined_for_GetFileTimeType;
  return S_OK;
}

static HRESULT GetPathProp(IArchiveUpdateCallback *callback, UInt32 index, UString &path)
{
  NWindows::NCOM::CPropVariant prop;
  RINOK(callback->GetProperty(index, kpidPath, &prop))
  if (prop.vt != VT_BSTR)
    return E_INVALIDARG;
  path = prop.bstrVal;
  return S_OK;
}

static HRESULT GetIsDirProp(IArchiveUpdateCallback *callback, UInt32 index, bool &isDir)
{
  NWindows::NCOM::CPropVariant prop;
  RINOK(callback->GetProperty(index, kpidIsDir, &prop))
  if (prop.vt == VT_EMPTY)
    isDir = false;
  else if (prop.vt == VT_BOOL)
    isDir = (prop.boolVal != VARIANT_FALSE);
  else
    return E_INVALIDARG;
  return S_OK;
}

static HRESULT ReadNewData(IArchiveUpdateCallback *callback, UInt32 index, CByteBuffer &data)
{
  CMyComPtr<ISequentialInStream> stream;
  RINOK(callback->GetStream(index, &stream))
  data.Free();
  if (stream)
  {
    CByteBuffer buf((size_t)kMaxTextSize + 1);
    size_t size = buf.Size();
    RINOK(ReadStream(stream, buf, &size))
    if (size > kMaxTextSize)
      return k_hres_TooLarge;
    data.CopyFrom(buf, size);
  }
  return callback->SetOperationResult(NUpdate::NOperationResult::kOK);
}

// One file of the new .xr file, as the update callback lists it.
struct CUpdateItem
{
  int IndexInArc;     // the entry it comes from, or -1
  bool NewData;
  bool Renamed;
  UString Path;       // for errors
  AString Name;
  AString Extension;  // of its text, see CEntry::Extension
  bool Raw;           // a .bin file
  CByteBuffer Data;   // new contents

  CUpdateItem(): IndexInArc(-1), NewData(false), Renamed(false), Raw(false) {}
};

// Names the engine would mix up: it compares them ignoring ASCII case. Particle effects and
// groups have names of their own.
static bool HasDuplicateNames(const CObjectVector<CUpdateItem> &items)
{
  std::vector<std::string> names;
  FOR_VECTOR (i, items)
  {
    AString name = items[i].Name;
    name += '|';
    name += items[i].Extension;
    name.MakeLower_Ascii();
    names.push_back(name.Ptr());
  }
  std::sort(names.begin(), names.end());
  for (size_t i = 1; i < names.size(); i++)
    if (names[i] == names[i - 1])
      return true;
  return false;
}

Z7_COM7F_IMF(CHandler::UpdateItems(ISequentialOutStream *outStream, UInt32 numItems,
    IArchiveUpdateCallback *callback))
{
  COM_TRY_BEGIN
  LastError.Empty();
  bool kindKnown = _isOpen;
  EKind kind = _kind;

  CObjectVector<CUpdateItem> items;
  for (UInt32 i = 0; i < numItems; i++)
  {
    Int32 newData;
    Int32 newProps;
    UInt32 indexInArc;
    RINOK(callback->GetUpdateItemInfo(i, &newData, &newProps, &indexInArc))
    const bool inArc = (indexInArc != (UInt32)(Int32)-1);
    if (inArc && indexInArc >= _entries.Size())
      return E_INVALIDARG;

    CUpdateItem ui;
    ui.IndexInArc = inArc ? (int)indexInArc : -1;
    ui.NewData = IntToBool(newData);
    if (inArc && !IntToBool(newProps))
    {
      const CEntry &entry = _entries[indexInArc];
      ui.Name = entry.Name;
      ui.Extension = entry.Extension;
      ui.Raw = entry.Raw;
      ui.Path = entry.GetPath();
    }
    else
    {
      bool isDir;
      RINOK(GetPathProp(callback, i, ui.Path))
      RINOK(GetIsDirProp(callback, i, isDir))
      // Folders come from the names of the entries in them.
      if (isDir)
        continue;
      RINOK(PathToEntryName(ui.Path, ui.Name, ui.Extension, ui.Raw))
      ui.Renamed = inArc;
    }

    if (ui.NewData)
    {
      RINOK(ReadNewData(callback, i, ui.Data))
      // A new .xr file gets the kind of the first text file.
      if (!kindKnown && !ui.Raw && FindKindOfText(ui.Data, ui.Data.Size(), kind))
        kindKnown = true;
    }
    items.Add(ui);
  }
  if (!kindKnown)
    return k_hres_WrongType;

  // 7-Zip lists the items sorted by name. Keep the file's order, with new entries at the end in
  // the order 7-Zip gives them (-1 is the largest index as unsigned).
  std::vector<unsigned> order(items.Size());
  for (unsigned k = 0; k < items.Size(); k++)
    order[k] = k;
  std::stable_sort(order.begin(), order.end(), [&items](unsigned a, unsigned b)
      { return (unsigned)items[a].IndexInArc < (unsigned)items[b].IndexInArc; });

  const CFormat &format = GetFormat(kind);
  CObjectVector<CNewEntry> newEntries;
  for (const unsigned k : order)
  {
    const CUpdateItem &ui = items[k];
    CNewEntry &ne = newEntries.AddNew();
    ne.Name = ui.Name;
    ne.Extension = ui.Extension;
    if (!HasExtension(format, ui.Extension))
      return k_hres_WrongType;
    if (format.MaxNameLen != 0 && ui.Name.Len() > format.MaxNameLen)
      return k_hres_NameTooLong;

    if (!ui.NewData)
    {
      const CEntry &entry = _entries[(unsigned)ui.IndexInArc];
      if (ui.Renamed && (ui.Extension != entry.Extension || ui.Raw != entry.Raw))
        return k_hres_WrongType;
      // A raw record keeps its name inside bytes the plugin doesn't understand.
      if (!ui.Renamed || (entry.Raw && ui.Name == entry.Name))
      {
        ne.Kept = true;
        ne.Record = entry.Record;
      }
      else if (entry.Raw)
        return k_hres_RawRename;
      else
      {
        ne.Text = entry.Text;
        ne.Template = entry.Record;
      }
      continue;
    }

    if (ui.Raw)
    {
      ne.Raw = true;
      ne.Record = ui.Data;
      continue;
    }
    EKind textKind;
    if (FindKindOfText(ui.Data, ui.Data.Size(), textKind) && textKind != kind)
      return k_hres_WrongType;
    ne.Text = ui.Data;
    // An edited or replaced entry: its old bytes are the template.
    if (ui.IndexInArc >= 0 && !_entries[(unsigned)ui.IndexInArc].Raw)
      ne.Template = _entries[(unsigned)ui.IndexInArc].Record;
  }

  if (HasDuplicateNames(items))
    return k_hres_NameInUse;

  CByteBuffer file;
  CBuildError error;
  const HRESULT res = format.Build(newEntries, _isOpen ? &_file : NULL, file, error);
  if (res != S_OK)
  {
    if (error.Index >= 0)
    {
      UString path = items[order[(unsigned)error.Index]].Path;
      path.Replace(L'/', L'\\');
      LastError = UnicodeStringToMultiByte(path, CP_UTF8);
      LastError += ": ";
    }
    LastError += error.Message;
    return res;
  }
  return WriteStream(outStream, file, file.Size());
  COM_TRY_END
}

} // namespace NXr
} // namespace NArchive
