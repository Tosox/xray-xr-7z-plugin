#pragma once

#include "Common/MyBuffer.h"
#include "Common/MyCom.h"
#include "Common/MyString.h"
#include "Common/MyTypes.h"

#include "Archive/IArchive.h"
#include <string>
#include <vector>

namespace NArchive {
namespace NXr {

struct CItem
{
    bool IsDir = false;
    UString Path;
    UInt64 Offset = 0;
    UInt64 Size = 0;
    UInt64 PackSize = 0;
    UInt32 Crc = 0;
    bool IsVirtual = false;
    std::vector<Byte> Data;
    // Original bytes for virtual items; used as write templates when recompiling LTX edits.
    std::vector<Byte> SourceBytes;
};

Z7_CLASS_IMP_CHandler_IInArchive_2(ISetProperties, IOutArchive)

private:
    enum class EMode
    {
        Ltx,
        Bin
    };

    enum class EFormatKind
    {
        Unknown,
        Shaders,
        Lanims,
        Particles,
        SoundEnvironment,
        ShadersXrlc,
        GameMtl
    };

    CMyComPtr<IInStream> _stream;
    UInt64 _phySize = 0;
    CObjectVector<CItem> _items;
    EMode _mode = EMode::Ltx;
    EFormatKind _formatKind = EFormatKind::Unknown;
    std::string _formatName = "XR";

    HRESULT Parse();

};

} // namespace NXr
} // namespace NArchive