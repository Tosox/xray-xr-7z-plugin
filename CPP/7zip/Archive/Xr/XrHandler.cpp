// XrHandler.cpp
// Reading side of the handler: listing, properties and extraction.

#include "StdAfx.h"

#include "Common/ComTry.h"
#include "Windows/PropVariant.h"

#include "7zip/Common/StreamUtils.h"

#include "XrHandler.h"

namespace NArchive {
namespace NXr {

enum
{
  kpidXrType = kpidUserDefined
};

static const Byte kProps[] =
{
  kpidPath,
  kpidSize,
  kpidPackSize
};

static const CStatProp kArcProps[] =
{
  { "XR-Type", kpidXrType, VT_BSTR }
};

IMP_IInArchive_Props
IMP_IInArchive_ArcProps_WITH_NAME

Z7_COM7F_IMF(CHandler::GetArchiveProperty(PROPID propID, PROPVARIANT *value))
{
  COM_TRY_BEGIN
  NWindows::NCOM::CPropVariant prop;
  switch (propID)
  {
    case kpidPhySize:
      if (_isOpen)
        prop = _phySize;
      break;
    case kpidXrType:
      if (_isOpen)
        prop = GetFormat(_kind).Name;
      break;
  }
  prop.Detach(value);
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::GetNumberOfItems(UInt32 *numItems))
{
  *numItems = _entries.Size();
  return S_OK;
}

Z7_COM7F_IMF(CHandler::GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value))
{
  COM_TRY_BEGIN
  NWindows::NCOM::CPropVariant prop;
  const CEntry &entry = _entries[index];
  switch (propID)
  {
    // The size is that of the text 7-Zip shows; the packed size that of the bytes in the file.
    case kpidPath:     prop = entry.GetPath(); break;
    case kpidSize:     prop = (UInt64)entry.GetData().Size(); break;
    case kpidPackSize: prop = (UInt64)entry.Record.Size(); break;
  }
  prop.Detach(value);
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::Open(IInStream *stream, const UInt64 * /* maxCheckStartPosition */,
    IArchiveOpenCallback * /* callback */))
{
  COM_TRY_BEGIN
  Close();
  UInt64 size;
  RINOK(InStream_GetSize_SeekToBegin(stream, size))
  if (size == 0 || size > kMaxFileSize)
    return S_FALSE;
  _file.Alloc((size_t)size);
  RINOK(ReadStream_FALSE(stream, _file, _file.Size()))
  if (!OpenFile(_file, _file.Size(), _kind, _entries))
  {
    _file.Free();
    return S_FALSE;
  }
  _phySize = size;
  _isOpen = true;
  return S_OK;
  COM_TRY_END
}

Z7_COM7F_IMF(CHandler::Close())
{
  _entries.Clear();
  _file.Free();
  _phySize = 0;
  _isOpen = false;
  return S_OK;
}

Z7_COM7F_IMF(CHandler::Extract(const UInt32 *indices, UInt32 numItems, Int32 testMode,
    IArchiveExtractCallback *extractCallback))
{
  COM_TRY_BEGIN
  const bool allFilesMode = (numItems == (UInt32)(Int32)-1);
  if (allFilesMode)
    numItems = _entries.Size();
  if (numItems == 0)
    return S_OK;

  UInt64 totalSize = 0;
  for (UInt32 i = 0; i < numItems; i++)
    totalSize += _entries[allFilesMode ? i : indices[i]].GetData().Size();
  RINOK(extractCallback->SetTotal(totalSize))

  UInt64 completed = 0;
  for (UInt32 i = 0; i < numItems; i++)
  {
    RINOK(extractCallback->SetCompleted(&completed))
    const UInt32 index = allFilesMode ? i : indices[i];
    const Int32 askMode = testMode ? NExtract::NAskMode::kTest : NExtract::NAskMode::kExtract;
    CMyComPtr<ISequentialOutStream> realOutStream;
    RINOK(extractCallback->GetStream(index, &realOutStream, askMode))
    if (!testMode && !realOutStream)
      continue;
    RINOK(extractCallback->PrepareOperation(askMode))
    const CByteBuffer &data = _entries[index].GetData();
    if (realOutStream)
    {
      RINOK(WriteStream(realOutStream, data, data.Size()))
    }
    realOutStream.Release();
    RINOK(extractCallback->SetOperationResult(NExtract::NOperationResult::kOK))
    completed += data.Size();
  }
  return extractCallback->SetCompleted(&completed);
  COM_TRY_END
}

} // namespace NXr
} // namespace NArchive
