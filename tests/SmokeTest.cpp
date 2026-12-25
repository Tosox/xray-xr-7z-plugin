// Checks that the build itself is sound: the CRC table is initialized and the
// plugin (.dll or .so) exports what 7-Zip expects, and nothing else.

#ifdef _WIN32
#include <windows.h>
#endif
#include <string.h>

#include <string>

#include <gtest/gtest.h>

#include "7zCrc.h"

#include "7zip/ICoder.h"
#include "7zip/Archive/IArchive.h"
#include "Common/MyWindows.h"
#include "Common/StringConvert.h"
#include "Windows/DLL.h"
#include "Windows/PropVariant.h"

#ifdef _WIN32
HINSTANCE g_hInstance; // 7-Zip's DLL.cpp wants one
#endif

namespace {

TEST(Smoke, CrcTableIsInitialized)
{
  // Standard CRC-32 check value.
  const char kInput[] = "123456789";
  EXPECT_EQ(CrcCalc(kInput, sizeof(kInput) - 1), 0xCBF43926u);
}

class PluginDll : public testing::Test
{
protected:
  void SetUp() override
  {
    ASSERT_TRUE(_library.Load(us2fs(MultiByteToUnicodeString(XR_PLUGIN_PATH, CP_UTF8))))
        << "cannot load " << XR_PLUGIN_PATH;
  }

  void *Get(const char *name) const { return (void *)GetProcAddress(_library.Get_HMODULE(), name); }

  // GetHandlerProperty2 for the plugin's only format; the caller owns the value.
  PROPVARIANT HandlerProperty(PROPID propID) const
  {
    typedef HRESULT (WINAPI *Func_GetHandlerProperty2)(UInt32 index, PROPID propID, PROPVARIANT *value);
    const auto getHandlerProperty2 = reinterpret_cast<Func_GetHandlerProperty2>(Get("GetHandlerProperty2"));
    PROPVARIANT value;
    value.vt = VT_EMPTY;
    if (getHandlerProperty2)
      EXPECT_EQ(getHandlerProperty2(0, propID, &value), S_OK);
    return value;
  }

  std::wstring HandlerString(PROPID propID) const
  {
    PROPVARIANT value = HandlerProperty(propID);
    std::wstring s;
    if (value.vt == VT_BSTR)
      s = value.bstrVal;
    NWindows::NCOM::PropVariant_Clear(&value);
    return s;
  }

  NWindows::NDLL::CLibrary _library;
};

TEST_F(PluginDll, RegistersOneFormat)
{
  typedef HRESULT (WINAPI *Func_GetNumberOfFormats)(UInt32 *numFormats);
  const auto getNumberOfFormats = reinterpret_cast<Func_GetNumberOfFormats>(Get("GetNumberOfFormats"));
  ASSERT_NE(getNumberOfFormats, nullptr);

  UInt32 numFormats = 0;
  ASSERT_EQ(getNumberOfFormats(&numFormats), S_OK);
  EXPECT_EQ(numFormats, 1u);
}

TEST_F(PluginDll, ExportsArchiveEntryPoints)
{
  for (const char *name : { "CreateObject", "GetHandlerProperty2", "GetIsArc", "GetModuleProp" })
    EXPECT_NE(Get(name), nullptr) << name;
}

// 7-Zip's DllExports2.cpp would also add a "Copy" codec and a "CRC32" hasher to 7-Zip.
TEST_F(PluginDll, ExportsNoCodecsOrHashers)
{
  for (const char *name : { "GetNumberOfMethods", "GetMethodProperty", "CreateDecoder", "CreateEncoder",
           "GetHashers", "SetCodecs" })
    EXPECT_EQ(Get(name), nullptr) << name;
}

TEST_F(PluginDll, DescribesTheXrFormat)
{
  EXPECT_EQ(HandlerString(NArchive::NHandlerPropID::kName), L"xr");
  EXPECT_EQ(HandlerString(NArchive::NHandlerPropID::kExtension), L"xr");
}

// 0xB0 belongs to the db plugin; with the same Id, 7-Zip would load only one of the two.
TEST_F(PluginDll, HasItsOwnFormatId)
{
  PROPVARIANT value = HandlerProperty(NArchive::NHandlerPropID::kClassID);
  ASSERT_EQ(value.vt, VT_BSTR);
  ASSERT_EQ(SysStringByteLen(value.bstrVal), sizeof(GUID));
  GUID clsid;
  memcpy(&clsid, value.bstrVal, sizeof(clsid));
  NWindows::NCOM::PropVariant_Clear(&value);
  EXPECT_EQ(clsid.Data4[5], 0xB1);
}

TEST_F(PluginDll, ReportsTheProjectVersion)
{
  typedef HRESULT (WINAPI *Func_GetModuleProp)(PROPID propID, PROPVARIANT *value);
  const auto getModuleProp = reinterpret_cast<Func_GetModuleProp>(Get("GetModuleProp"));
  ASSERT_NE(getModuleProp, nullptr);

  PROPVARIANT value;
  value.vt = VT_EMPTY;
  ASSERT_EQ(getModuleProp(NModulePropID::kVersion, &value), S_OK);
  ASSERT_EQ(value.vt, VT_UI4);
  const std::string version = std::to_string(value.ulVal >> 16) + "." + std::to_string(value.ulVal & 0xFFFF) + ".";
  EXPECT_EQ(std::string(XR_VERSION).rfind(version, 0), 0u) << XR_VERSION;
}

#ifdef _WIN32
// What Explorer shows in the DLL's properties, from Xr.rc.in.
TEST(PluginFile, CarriesTheProjectVersion)
{
  DWORD handle = 0;
  const DWORD size = GetFileVersionInfoSizeA(XR_PLUGIN_PATH, &handle);
  ASSERT_NE(size, 0u);
  std::string info(size, '\0');
  ASSERT_TRUE(GetFileVersionInfoA(XR_PLUGIN_PATH, 0, size, &info[0]));

  const char *value = nullptr;
  UINT len = 0;
  ASSERT_TRUE(VerQueryValueA(&info[0], "\\StringFileInfo\\040904B0\\FileVersion", (void **)&value, &len));
  EXPECT_STREQ(value, XR_VERSION);
  ASSERT_TRUE(VerQueryValueA(&info[0], "\\StringFileInfo\\040904B0\\ProductName", (void **)&value, &len));
  EXPECT_STREQ(value, "Xray XR 7z Plugin");
}
#endif

// Read by the Tosox/7zip fork; the name must be undecorated, also on Win32.
TEST_F(PluginDll, ExportsFormatOptions)
{
  typedef HRESULT (WINAPI *Func_GetFormatOptions)(UInt32 formatIndex, PROPVARIANT *value);
  const auto getFormatOptions = reinterpret_cast<Func_GetFormatOptions>(Get("GetFormatOptions"));
  ASSERT_NE(getFormatOptions, nullptr);

  PROPVARIANT value;
  value.vt = VT_EMPTY;
  ASSERT_EQ(getFormatOptions(0, &value), S_OK);
  ASSERT_EQ(value.vt, VT_BSTR);
  const std::wstring schema = value.bstrVal;
  SysFreeString(value.bstrVal);
  EXPECT_EQ(schema.rfind(L"version=1\n", 0), 0u);
  EXPECT_NE(schema.find(L"\nignore=level|threads|memory|volumes\n"), std::wstring::npos);
}

} // namespace
