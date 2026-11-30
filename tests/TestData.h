// Builds .xr files for tests from the format descriptions, independently of the plugin's writer.

#ifndef XR_TESTS_TEST_DATA_H
#define XR_TESTS_TEST_DATA_H

#include <string.h>

#include <string>
#include <utility>
#include <vector>

#include "Common/MyBuffer.h"
#include "Common/MyCom.h"
#include "Common/MyTypes.h"
#include "7zip/Common/StreamObjects.h"

namespace NXrTest {

typedef std::vector<Byte> CBytes;

inline CBytes ToBytes(const CByteBuffer &buffer)
{
  const Byte *data = buffer;
  return CBytes(data, data + buffer.Size());
}

inline CBytes ToBytes(const std::string &s)
{
  return CBytes(s.begin(), s.end());
}

inline std::string ToString(const CBytes &bytes)
{
  return std::string(bytes.begin(), bytes.end());
}

inline void PutU16(CBytes &out, UInt16 v)
{
  out.push_back((Byte)v);
  out.push_back((Byte)(v >> 8));
}

inline void PutU32(CBytes &out, UInt32 v)
{
  for (int i = 0; i < 4; i++)
    out.push_back((Byte)(v >> (8 * i)));
}

inline void PutF32(CBytes &out, float f)
{
  UInt32 bits;
  memcpy(&bits, &f, sizeof(bits));
  PutU32(out, bits);
}

inline void PutStringZ(CBytes &out, const std::string &s)
{
  out.insert(out.end(), s.begin(), s.end());
  out.push_back(0);
}

inline void PutChunk(CBytes &out, UInt32 id, const CBytes &payload)
{
  PutU32(out, id);
  PutU32(out, (UInt32)payload.size());
  out.insert(out.end(), payload.begin(), payload.end());
}

inline CBytes NumberedChunks(const std::vector<CBytes> &records)
{
  CBytes out;
  for (size_t i = 0; i < records.size(); i++)
    PutChunk(out, (UInt32)i, records[i]);
  return out;
}

// --- shaders_xrlc.xr: char name[128], UInt32 flags, float translucency, ambient, lm_density

inline CBytes XrlcRecord(const std::string &name, UInt32 flags, float translucency, float ambient, float density,
    const CBytes &padding = {})
{
  CBytes out(128, 0);
  memcpy(out.data(), name.data(), name.size());
  memcpy(out.data() + name.size() + 1, padding.data(), padding.size());
  PutU32(out, flags);
  PutF32(out, translucency);
  PutF32(out, ambient);
  PutF32(out, density);
  return out;
}

inline CBytes XrlcFile(const std::vector<CBytes> &records)
{
  CBytes out;
  for (const CBytes &r : records)
    out.insert(out.end(), r.begin(), r.end());
  return out;
}

// --- senvironment.xr: chunks 0..n of UInt32 version, name, 12 floats, UInt32 EAX environment

inline CBytes SenvRecord(const std::string &name, float first, UInt32 environment, UInt32 version = 4)
{
  CBytes out;
  PutU32(out, version);
  PutStringZ(out, name);
  for (int i = 0; i < 12; i++)
    PutF32(out, first + (float)i * 0.25f);
  PutU32(out, environment);
  return out;
}

inline CBytes SenvFile(const std::vector<CBytes> &records)
{
  return NumberedChunks(records);
}

// --- lanims.xr: chunk 0 = UInt16 1, chunk 1 = items 0..n, each with chunk 1 (name, fps, frame
// count) and chunk 2 (count, then frame and color pairs)

typedef std::vector<std::pair<UInt32, UInt32> > CKeys;

inline CBytes LanimRecord(const std::string &name, float fps, UInt32 frameCount, const CKeys &keys)
{
  CBytes common;
  PutStringZ(common, name);
  PutF32(common, fps);
  PutU32(common, frameCount);
  CBytes keyData;
  PutU32(keyData, (UInt32)keys.size());
  for (const auto &key : keys)
  {
    PutU32(keyData, key.first);
    PutU32(keyData, key.second);
  }
  CBytes out;
  PutChunk(out, 1, common);
  PutChunk(out, 2, keyData);
  return out;
}

inline CBytes LanimsFile(const std::vector<CBytes> &records, UInt16 version = 1)
{
  CBytes versionData;
  PutU16(versionData, version);
  CBytes out;
  PutChunk(out, 0, versionData);
  PutChunk(out, 1, NumberedChunks(records));
  return out;
}

// An IInStream over a byte vector that must outlive it.
inline CMyComPtr<IInStream> MakeInStream(const CBytes &bytes)
{
  CBufInStream *spec = new CBufInStream;
  CMyComPtr<IInStream> stream = spec;
  spec->Init(bytes.data(), bytes.size());
  return stream;
}

} // namespace NXrTest

#endif
