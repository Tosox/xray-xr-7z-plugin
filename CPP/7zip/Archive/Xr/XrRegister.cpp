#include "StdAfx.h"

#include "7zip/Common/RegisterArc.h"

#include "XrHandler.h"

namespace NArchive {
namespace NXr {

static const char kExts[] = "xr";

IMP_CreateArcIn
IMP_CreateArcOut

REGISTER_ARC_R(
    "xr",
    kExts,
    NULL,
    0xB0,
    0,
    NULL,
    0,
    0,
    0,
    CreateArc,
    CreateArcOut,
    NULL)

} // namespace NXr
} // namespace NArchive
