// XrChunks.h
// Binary building blocks of .xr files: little-endian values, zero-terminated strings and
// X-Ray chunks (UInt32 id, UInt32 size, then the payload).

#ifndef ZIP7_INC_XR_CHUNKS_H
#define ZIP7_INC_XR_CHUNKS_H

#include <vector>

#include "Common/MyBuffer.h"
#include "Common/MyString.h"
#include "Common/MyTypes.h"
#include "Common/MyVector.h"

namespace NArchive {
namespace NXr {

const unsigned kChunkHeaderSize = 8;

struct CChunk
{
  UInt32 Id;
  size_t Offset; // of the payload, from the start of the buffer
  size_t Size;
};

// Reads the chunks that fill p[0, size) exactly; fails if the last one runs past the end.
bool ReadChunks(const Byte *p, size_t size, CRecordVector<CChunk> &chunks);

// The engine reads a list as chunks 0, 1, 2, ... and stops at the first missing id.
bool IsNumberedList(const CRecordVector<CChunk> &chunks);

class CByteReader
{
  const Byte *_p;
  size_t _size;
  size_t _pos;

public:
  CByteReader(const Byte *p, size_t size): _p(p), _size(size), _pos(0) {}

  bool ReadByte(Byte &value)
  {
    if (GetRemaining() < 1)
      return false;
    value = _p[_pos++];
    return true;
  }
  bool ReadUInt16(UInt16 &value);
  bool ReadUInt32(UInt32 &value);
  bool ReadFloat(float &value);
  // Up to the terminating zero, which is consumed; fails if there is none.
  bool ReadStringZ(AString &s);
  bool Skip(size_t size)
  {
    if (size > GetRemaining())
      return false;
    _pos += size;
    return true;
  }

  size_t GetRemaining() const { return _size - _pos; }
  bool IsAtEnd() const { return _pos == _size; }
};

class CByteWriter
{
  std::vector<Byte> _buf;

public:
  void WriteBytes(const void *data, size_t size);
  void WriteUInt16(UInt16 value);
  void WriteUInt32(UInt32 value);
  void WriteFloat(float value);
  void WriteStringZ(const AString &s);
  void WriteChunk(UInt32 id, const Byte *data, size_t size);
  void WriteChunk(UInt32 id, const CByteWriter &payload) { WriteChunk(id, payload.GetData(), payload.GetSize()); }

  const Byte *GetData() const { return _buf.data(); }
  size_t GetSize() const { return _buf.size(); }
  void CopyTo(CByteBuffer &dest) const { dest.CopyFrom(GetData(), GetSize()); }
};

} // namespace NXr
} // namespace NArchive

#endif
