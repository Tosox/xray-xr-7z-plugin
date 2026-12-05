// XrRegister.cpp

#include "StdAfx.h"

#include "Windows/PropVariant.h"

#include "7zip/Common/RegisterArc.h"

#include "XrHandler.h"

namespace NArchive {
namespace NXr {

IMP_CreateArcIn
IMP_CreateArcOut

static const char k_Exts[] = "xr";

API_FUNC_static_IsArc IsArc_Xr(const Byte *p, size_t size)
{
  return CheckFileStart(p, size);
}
}

/*
  Files named *.xr are opened as xr first. Any other file is offered to the format only if
  IsArc_Xr() accepts its start, so renamed files such as particles_cop.xr.bak open too. There
  are no signatures: the files start with small chunk ids or a name, which 7-Zip would also find
  in the middle of other files.

  0xB0 is the db plugin's (xray-db-7z-plugin), so both plugins can be installed together.
*/
REGISTER_ARC_R(
    "xr", k_Exts, NULL, 0xB1,
    0, NULL,  // no signature
    0,
    0,
    0,
    CreateArc, CreateArcOut,
    IsArc_Xr)

/*
  Describes the properties of SetProperties() for the Tosox/7zip fork, which
  shows them as controls in the "Add to Archive" dialog. See DOC/format-options.md
  in https://github.com/Tosox/7zip. Stock 7-Zip never calls this.
*/
static const char k_FormatOptions[] =
    "version=1\n"
    // The Add dialog's settings that don't apply to .xr files, and splitting, as the games can't
    // read split files.
    "ignore=level|threads|memory|volumes\n";

} // namespace NXr
} // namespace NArchive

STDAPI GetFormatOptions(UInt32 formatIndex, PROPVARIANT *value);
STDAPI GetFormatOptions(UInt32 formatIndex, PROPVARIANT *value)
{
  NWindows::NCOM::CPropVariant prop;
  if (formatIndex == 0)
    prop = NArchive::NXr::k_FormatOptions;
  prop.Detach(value);
  return S_OK;
}
