// XrHandler.h

#ifndef ZIP7_INC_XR_HANDLER_H
#define ZIP7_INC_XR_HANDLER_H

#include "Common/MyCom.h"

#include "7zip/Archive/IArchive.h"

#include "XrFormat.h"

namespace NArchive {
namespace NXr {

// .xr files are a few MiB; anything much larger isn't one.
const UInt64 kMaxFileSize = (UInt64)1 << 28;

// A text file added to an .xr file; larger ones are certainly a mistake.
const UInt64 kMaxTextSize = (UInt64)1 << 24;

Z7_CLASS_IMP_CHandler_IInArchive_2(
    ISetProperties,
    IOutArchive
)
  bool _isOpen;
  EKind _kind;
  UInt64 _phySize;
  CByteBuffer _file; // what was opened: an update keeps some of its values
  CObjectVector<CEntry> _entries;

public:
  CHandler(): _isOpen(false), _kind(kKind_ShadersXrlc), _phySize(0) {}

  // Why the last update failed, for text that doesn't compile: "name.ltx: line 3: ...".
  // 7-Zip itself shows only the HRESULT; the tests read this.
  AString LastError;
};

} // namespace NXr
} // namespace NArchive

#endif
