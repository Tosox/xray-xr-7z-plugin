// XrParticleActions.cpp
// The SDK's particle actions, after the X-Ray SDK's ParticleEffectActions and xrParticles, which
// the code follows step by step so that compiled actions have the same bits.

#include "StdAfx.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include <vector>

#include "XrParticleActions.h"

namespace NArchive {
namespace NXr {

// --- The action types -------------------------------------------------------------------

/*
  The parameters of each type, as names separated by '|'. The editor keeps each kind of parameter
  in a map, so they are stored, and numbered in .pe files (flt_0000, ...), in the order of their
  names.
*/
struct CActionInfo
{
  UInt32 Type;
  const char *Title;
  const char *Floats;
  const char *Vectors;
  const char *Domains;
  const char *Bools;
  const char *Ints;
};

static const CActionInfo kActionInfos[] =
{
  { 0, "Avoid", "Epsilon|Look Ahead|Magnitude", "", "Position", "Allow Rotate", "" },
  { 1, "Bounce", "Cutoff|Friction|Resilience", "", "Position", "Allow Rotate", "" },
  { 3, "Copy VertexB", "", "", "", "Copy Position", "" },
  { 4, "Damping", "V High|V Low", "Damping", "", "", "" },
  { 5, "Explosion", "Age|Epsilon|Magnitude|Standart Dev|Velocity", "Center", "", "Allow Rotate", "" },
  { 6, "Follow", "Epsilon|Magnitude|Max Radius", "", "", "", "" },
  { 7, "Gravitate", "Epsilon|Magnitude|Max Radius", "", "", "", "" },
  { 8, "Gravity", "", "Direction", "", "Allow Rotate", "" },
  { 9, "Jet", "Epsilon|Magnitude|Max Radius", "Center", "Accelerate", "Allow Rotate", "" },
  { 10, "Kill Old", "Age Limit", "", "", "Kill Less Than", "" },
  { 11, "Match Velocity", "Epsilon|Magnitude|Max Radius", "", "", "", "" },
  { 12, "Move", "", "", "", "", "" },
  { 13, "Orbit Line", "Epsilon|Magnitude|Max Radius", "Axis|Position", "", "Allow Rotate", "" },
  { 14, "Orbit Point", "Epsilon|Magnitude|Max Radius", "Center", "", "Allow Rotate", "" },
  { 15, "Random Accel", "", "", "Accelerate", "Allow Rotate", "" },
  { 16, "Random Displace", "", "", "Displace", "Allow Rotate", "" },
  { 17, "Random Velocity", "", "", "Velocity", "Allow Rotate", "" },
  { 18, "Restore", "Time", "", "", "", "" },
  { 19, "Sink", "", "", "Domain", "Allow Rotate|Kill Inside", "" },
  { 20, "Sink Velocity", "", "", "Domain", "Allow Rotate|Kill Inside", "" },
  { 21, "Source", "Age Sigma|Color\\Alpha|Parent Motion|Rate|Starting Age", "", "Color|Domain|Rotation|Size|Velocity",
      "Allow Rotate|Single Size", "" },
  { 22, "Speed Limit", "Max Speed|Min Speed", "", "", "", "" },
  { 23, "Target Color", "Alpha|Scale|TimeFrom|TimeTo", "Color", "", "", "" },
  { 24, "Target Size", "", "Scale|Size", "", "", "" },
  { 25, "Target Rotate", "Scale", "Rotation", "", "", "" },
  { 26, "Target Rotate", "Scale", "Rotation", "", "", "" },
  { 27, "Target Velocity", "Scale", "Velocity", "", "Allow Rotate", "" },
  { 28, "Target Velocity", "Scale", "Velocity", "", "Allow Rotate", "" },
  { 29, "Vortex", "Epsilon|Magnitude|Max Radius", "Axis|Center", "", "Allow Rotate", "" },
  { 30, "Turbulence", "Delta|Frequency|Magnitude", "Movement", "", "", "Octaves" },
  { 31, "Scatter", "Epsilon|Magnitude|Max Radius", "Center", "", "Allow Rotate", "" }
};

// Older SDKs saved Target Color with version 0 and without TimeFrom and TimeTo.
static const char * const kTargetColorFloatsV0 = "Alpha|Scale";

static const UInt32 kType_TargetColor = 23;

static const char * const kDomainTypes[] =
    { "Point", "Line", "Triangle", "Plane", "Box", "Sphere", "Cylinder", "Cone", "Blob", "Disc", "Rectangle" };

static const CFlagName kActionFlags[] = { { 1 << 0, "enabled" }, { 1 << 1, "draw" } };

static const CActionInfo *FindInfo(UInt32 type)
{
  for (unsigned i = 0; i < Z7_ARRAY_SIZE(kActionInfos); i++)
    if (kActionInfos[i].Type == type)
      return &kActionInfos[i];
  return NULL;
}

static void SplitNames(const char *list, AStringVector &names)
{
  names.Clear();
  while (*list)
  {
    const char *end = strchr(list, '|');
    if (!end)
      end = list + strlen(list);
    names.AddNew().SetFrom(list, (unsigned)(end - list));
    list = *end ? end + 1 : end;
  }
}

// The names of an action's parameters, by kind.
struct CParamNames
{
  AStringVector Floats, Vectors, Domains, Bools, Ints;

  CParamNames(const CActionInfo &info, UInt32 version)
  {
    SplitNames(info.Type == kType_TargetColor && version == 0 ? kTargetColorFloatsV0 : info.Floats, Floats);
    SplitNames(info.Vectors, Vectors);
    SplitNames(info.Domains, Domains);
    SplitNames(info.Bools, Bools);
    SplitNames(info.Ints, Ints);
  }
};

// --- Editor data ------------------------------------------------------------------------

bool ReadEditorActions(const Byte *p, size_t size, CObjectVector<CParticleAction> &actions)
{
  actions.Clear();
  CByteReader reader(p, size);
  UInt32 count;
  if (!reader.ReadUInt32(count))
    return false;
  for (UInt32 i = 0; i < count; i++)
  {
    CParticleAction &a = actions.AddNew();
    if (!reader.ReadUInt32(a.Type) || !reader.ReadUInt32(a.Version) || a.Version > 1
        || !reader.ReadStringZ(a.Name) || !reader.ReadUInt32(a.Flags))
      return false;
    const CActionInfo *info = FindInfo(a.Type);
    if (!info)
      return false;
    const CParamNames names(*info, a.Version);
    for (unsigned k = 0; k < names.Floats.Size() + names.Vectors.Size() * 3; k++)
    {
      float f;
      if (!reader.ReadFloat(f))
        return false;
      if (k < names.Floats.Size())
        a.Floats.Add(f);
      else
        a.Vectors.Add(f);
    }
    for (unsigned k = 0; k < names.Domains.Size(); k++)
    {
      CParticleDomain &d = a.Domains.AddNew();
      if (!reader.ReadUInt32(d.Type))
        return false;
      for (unsigned j = 0; j < 9; j++)
        if (!reader.ReadFloat(d.V[j]))
          return false;
    }
    a.Bools.Alloc(names.Bools.Size());
    for (unsigned k = 0; k < names.Bools.Size(); k++)
      if (!reader.ReadByte(a.Bools[k]))
        return false;
    for (unsigned k = 0; k < names.Ints.Size(); k++)
    {
      UInt32 v;
      if (!reader.ReadUInt32(v))
        return false;
      a.Ints.Add((Int32)v);
    }
  }
  return reader.IsAtEnd();
}

void WriteEditorActions(const CObjectVector<CParticleAction> &actions, CByteWriter &writer)
{
  writer.WriteUInt32(actions.Size());
  FOR_VECTOR (i, actions)
  {
    const CParticleAction &a = actions[i];
    writer.WriteUInt32(a.Type);
    writer.WriteUInt32(a.Version);
    writer.WriteStringZ(a.Name);
    writer.WriteUInt32(a.Flags);
    FOR_VECTOR (k, a.Floats)
      writer.WriteFloat(a.Floats[k]);
    FOR_VECTOR (k, a.Vectors)
      writer.WriteFloat(a.Vectors[k]);
    FOR_VECTOR (k, a.Domains)
    {
      writer.WriteUInt32(a.Domains[k].Type);
      for (unsigned j = 0; j < 9; j++)
        writer.WriteFloat(a.Domains[k].V[j]);
    }
    writer.WriteBytes(a.Bools, a.Bools.Size());
    FOR_VECTOR (k, a.Ints)
      writer.WriteUInt32((UInt32)a.Ints[k]);
  }
}

// --- Compiling --------------------------------------------------------------------------

namespace {

// pVector and Fvector of the SDK, with the same operations in the same order.
struct CVec
{
  float x, y, z;
};

CVec MakeVec(float x, float y, float z)
{
  CVec v = { x, y, z };
  return v;
}

CVec Sub(const CVec &a, const CVec &b) { return MakeVec(a.x - b.x, a.y - b.y, a.z - b.z); }
CVec Mul(const CVec &a, float s) { return MakeVec(a.x * s, a.y * s, a.z * s); }
float Dot(const CVec &a, const CVec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
CVec Cross(const CVec &a, const CVec &b)
{
  return MakeVec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
float Length(const CVec &a) { return sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); }
float Length2(const CVec &a) { return a.x * a.x + a.y * a.y + a.z * a.z; }

CVec Div(const CVec &a, float s)
{
  const float invs = 1.0f / s;
  return MakeVec(a.x * invs, a.y * invs, a.z * invs);
}

void NormalizeSafe(CVec &a)
{
  float magnitude = a.x * a.x + a.y * a.y + a.z * a.z;
  if (magnitude > FLT_MIN)
  {
    magnitude = sqrtf(1 / magnitude);
    a.x *= magnitude;
    a.y *= magnitude;
    a.z *= magnitude;
  }
}

// Writes the compiled list, and which of its bytes are defined.
class CCompiler
{
  CByteWriter &_writer;
  std::vector<Byte> _mask;

public:
  CCompiler(CByteWriter &writer): _writer(writer) {}

  void UInt32(::UInt32 v, ::UInt32 definedBits = 0xFFFFFFFF)
  {
    _writer.WriteUInt32(v);
    for (unsigned i = 0; i < 4; i++)
      _mask.push_back((Byte)(definedBits >> (8 * i)));
  }
  void Float(float v, bool defined = true)
  {
    _writer.WriteFloat(v);
    _mask.insert(_mask.end(), 4, defined ? 0xFF : 0);
  }
  void Vector(const CVec &v)
  {
    Float(v.x);
    Float(v.y);
    Float(v.z);
  }
  void CopyMask(CByteBuffer &mask) const { mask.CopyFrom(_mask.data(), _mask.size()); }
};

// The pDomain constructor. Fields the type doesn't use stay undefined (zero, masked out).
void CompileDomain(const CParticleDomain &d, CCompiler &out)
{
  // p1, p2, u, v, radius1, radius2, radius1Sqr, radius2Sqr
  float f[16];
  bool defined[16];
  memset(f, 0, sizeof(f));
  memset(defined, 0, sizeof(defined));
  CVec p1 = MakeVec(0, 0, 0), p2 = p1, u = p1, v = p1;
  float radius1 = 0, radius2 = 0, radius1Sqr = 0, radius2Sqr = 0;
  bool hasP1 = false, hasP2 = false, hasU = false, hasV = false;
  bool hasR1 = false, hasR2 = false, hasR1Sqr = false, hasR2Sqr = false;
  const float *a = d.V;

  switch (d.Type)
  {
    case 0: // point
      p1 = MakeVec(a[0], a[1], a[2]);
      hasP1 = true;
      break;
    case 1: // line
    {
      p1 = MakeVec(a[0], a[1], a[2]);
      const CVec tmp = MakeVec(a[3], a[4], a[5]);
      p2 = Sub(tmp, p1);
      hasP1 = hasP2 = true;
      break;
    }
    case 4: // box
      if (a[0] < a[3]) { p1.x = a[0]; p2.x = a[3]; } else { p1.x = a[3]; p2.x = a[0]; }
      if (a[1] < a[4]) { p1.y = a[1]; p2.y = a[4]; } else { p1.y = a[4]; p2.y = a[1]; }
      if (a[2] < a[5]) { p1.z = a[2]; p2.z = a[5]; } else { p1.z = a[5]; p2.z = a[2]; }
      hasP1 = hasP2 = true;
      break;
    case 2: // triangle
    case 10: // rectangle
    {
      p1 = MakeVec(a[0], a[1], a[2]);
      if (d.Type == 2)
      {
        const CVec tp2 = MakeVec(a[3], a[4], a[5]);
        const CVec tp3 = MakeVec(a[6], a[7], a[8]);
        u = Sub(tp2, p1);
        v = Sub(tp3, p1);
      }
      else
      {
        u = MakeVec(a[3], a[4], a[5]);
        v = MakeVec(a[6], a[7], a[8]);
      }
      radius1Sqr = Length(u);
      const CVec tu = Div(u, radius1Sqr);
      radius2Sqr = Length(v);
      const CVec tv = Div(v, radius2Sqr);
      p2 = Cross(tu, tv);
      NormalizeSafe(p2);
      radius1 = -Dot(p1, p2);
      hasP1 = hasP2 = hasU = hasV = hasR1 = hasR1Sqr = hasR2Sqr = true;
      break;
    }
    case 3: // plane
      p1 = MakeVec(a[0], a[1], a[2]);
      p2 = MakeVec(a[3], a[4], a[5]);
      NormalizeSafe(p2);
      radius1 = -Dot(p1, p2);
      hasP1 = hasP2 = hasR1 = true;
      break;
    case 5: // sphere
      p1 = MakeVec(a[0], a[1], a[2]);
      if (a[3] > a[4]) { radius1 = a[3]; radius2 = a[4]; } else { radius1 = a[4]; radius2 = a[3]; }
      radius1Sqr = radius1 * radius1;
      radius2Sqr = radius2 * radius2;
      hasP1 = hasR1 = hasR2 = hasR1Sqr = hasR2Sqr = true;
      break;
    case 6: // cylinder
    case 7: // cone
    {
      p1 = MakeVec(a[0], a[1], a[2]);
      const CVec tmp = MakeVec(a[3], a[4], a[5]);
      p2 = Sub(tmp, p1);
      if (a[6] > a[7]) { radius1 = a[6]; radius2 = a[7]; } else { radius1 = a[7]; radius2 = a[6]; }
      radius1Sqr = radius1 * radius1;
      CVec n = p2;
      const float p2l2 = Length2(n);
      NormalizeSafe(n);
      radius2Sqr = p2l2 != 0 ? 1.0f / p2l2 : 0.0f;
      CVec basis = MakeVec(1.0f, 0.0f, 0.0f);
      if (fabsf(Dot(basis, n)) > 0.999)
        basis = MakeVec(0.0f, 1.0f, 0.0f);
      u = Sub(basis, Mul(n, Dot(basis, n)));
      NormalizeSafe(u);
      v = Cross(n, u);
      hasP1 = hasP2 = hasU = hasV = hasR1 = hasR2 = hasR1Sqr = hasR2Sqr = true;
      break;
    }
    case 8: // blob
    {
      p1 = MakeVec(a[0], a[1], a[2]);
      radius1 = a[3];
      const float tmp = 1.f / radius1;
      radius2Sqr = -0.5f * (tmp * tmp);
      radius2 = (1.f / 2.506628274631000502415765284811045253006f) * tmp;
      hasP1 = hasR1 = hasR2 = hasR2Sqr = true;
      break;
    }
    case 9: // disc
    {
      p1 = MakeVec(a[0], a[1], a[2]);
      p2 = MakeVec(a[3], a[4], a[5]);
      NormalizeSafe(p2);
      if (a[6] > a[7]) { radius1 = a[6]; radius2 = a[7]; } else { radius1 = a[7]; radius2 = a[6]; }
      CVec basis = MakeVec(1.0f, 0.0f, 0.0f);
      if (fabsf(Dot(basis, p2)) > 0.999)
        basis = MakeVec(0.0f, 1.0f, 0.0f);
      u = Sub(basis, Mul(p2, Dot(basis, p2)));
      NormalizeSafe(u);
      v = Cross(p2, u);
      radius1Sqr = -Dot(p1, p2);
      hasP1 = hasP2 = hasU = hasV = hasR1 = hasR2 = hasR1Sqr = true;
      break;
    }
  }

  const CVec *vecs[4] = { &p1, &p2, &u, &v };
  const bool hasVecs[4] = { hasP1, hasP2, hasU, hasV };
  for (unsigned i = 0; i < 4; i++)
  {
    if (!hasVecs[i])
      continue;
    f[i * 3] = vecs[i]->x;
    f[i * 3 + 1] = vecs[i]->y;
    f[i * 3 + 2] = vecs[i]->z;
    defined[i * 3] = defined[i * 3 + 1] = defined[i * 3 + 2] = true;
  }
  const float radii[4] = { radius1, radius2, radius1Sqr, radius2Sqr };
  const bool hasRadii[4] = { hasR1, hasR2, hasR1Sqr, hasR2Sqr };
  for (unsigned i = 0; i < 4; i++)
  {
    if (hasRadii[i])
    {
      f[12 + i] = radii[i];
      defined[12 + i] = true;
    }
  }

  out.UInt32(d.Type);
  for (unsigned i = 0; i < 16; i++)
    out.Float(f[i], defined[i]);
}

// Looks up an action's parameters by the names of the SDK.
class CParams
{
  const CParticleAction &_a;
  CParamNames _names;

  static unsigned Find(const AStringVector &names, const char *name)
  {
    FOR_VECTOR (i, names)
      if (names[i] == name)
        return i;
    return names.Size(); // can't happen: the names are this file's own
  }

public:
  CParams(const CParticleAction &a, const CActionInfo &info): _a(a), _names(info, a.Version) {}

  float F(const char *name) const { return _a.Floats[Find(_names.Floats, name)]; }
  CVec V(const char *name) const
  {
    const unsigned i = Find(_names.Vectors, name) * 3;
    return MakeVec(_a.Vectors[i], _a.Vectors[i + 1], _a.Vectors[i + 2]);
  }
  const CParticleDomain &D(const char *name) const { return _a.Domains[Find(_names.Domains, name)]; }
  bool B(const char *name) const { return _a.Bools[Find(_names.Bools, name)] != 0; }
  ::UInt32 BRaw(const char *name) const { return _a.Bools[Find(_names.Bools, name)]; }
  Int32 I(const char *name) const { return _a.Ints[Find(_names.Ints, name)]; }
};

const UInt32 kAllowRotate = 1 << 1;
const float kEpsL = 0.0010000f;

UInt32 AllowRotate(UInt32 flags, bool allow)
{
  return allow ? (flags | kAllowRotate) : (flags & ~kAllowRotate);
}

// The p... functions of the SDK: one runtime action, as "UInt32 type", then its Save().
void CompileAction(const CParticleAction &a, const CActionInfo &info, CCompiler &out)
{
  const CParams p(a, info);
  UInt32 type = a.Type;
  if (type == 26 || type == 28) // the "D" variants compile to the plain ones
    type--;
  UInt32 flags = 0;
  if (info.Bools && strstr(info.Bools, "Allow Rotate") && type != 21)
    flags = AllowRotate(0, p.B("Allow Rotate"));
  if (type == 21)
  {
    flags = (p.B("Single Size") ? (1u << 29) : 0) | (1u << 31);
    flags = AllowRotate(flags, p.B("Allow Rotate"));
  }

  // Older SDKs didn't clear the flags first, and bit 0 was left set at times; nothing reads it.
  out.UInt32(type);
  out.UInt32(flags, 0xFFFFFFFE);
  out.UInt32(type);
  switch (type)
  {
    case 0: // avoid
      CompileDomain(p.D("Position"), out);
      out.Float(p.F("Look Ahead"));
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Epsilon"));
      break;
    case 1: // bounce
    {
      CompileDomain(p.D("Position"), out);
      out.Float(1.0f - p.F("Friction"));
      out.Float(p.F("Resilience"));
      const float cutoff = p.F("Cutoff");
      out.Float(cutoff * cutoff);
      break;
    }
    case 3: // copy vertex B
      out.UInt32(p.BRaw("Copy Position"));
      break;
    case 4: // damping
    {
      out.Vector(p.V("Damping"));
      const float vlow = p.F("V Low"), vhigh = p.F("V High");
      out.Float(vlow * vlow);
      out.Float(vhigh * vhigh);
      break;
    }
    case 5: // explosion
    {
      out.Vector(p.V("Center"));
      out.Float(p.F("Velocity"));
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Standart Dev"));
      out.Float(p.F("Age"));
      const float epsilon = p.F("Epsilon");
      out.Float(epsilon < 0.0f ? kEpsL : epsilon);
      break;
    }
    case 6: // follow
    case 7: // gravitate
    case 11: // match velocity
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Epsilon"));
      out.Float(p.F("Max Radius"));
      break;
    case 8: // gravity
      out.Vector(p.V("Direction"));
      break;
    case 9: // jet
      out.Vector(p.V("Center"));
      CompileDomain(p.D("Accelerate"), out);
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Epsilon"));
      out.Float(p.F("Max Radius"));
      break;
    case 10: // kill old
      out.Float(p.F("Age Limit"));
      out.UInt32(p.BRaw("Kill Less Than"));
      break;
    case 12: // move
      break;
    case 13: // orbit line
    case 29: // vortex
    {
      out.Vector(p.V(type == 13 ? "Position" : "Center"));
      CVec axis = p.V("Axis");
      NormalizeSafe(axis);
      out.Vector(axis);
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Epsilon"));
      out.Float(p.F("Max Radius"));
      break;
    }
    case 14: // orbit point
    case 31: // scatter
      out.Vector(p.V("Center"));
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Epsilon"));
      out.Float(p.F("Max Radius"));
      break;
    case 15: // random accel
      CompileDomain(p.D("Accelerate"), out);
      break;
    case 16: // random displace
      CompileDomain(p.D("Displace"), out);
      break;
    case 17: // random velocity
      CompileDomain(p.D("Velocity"), out);
      break;
    case 18: // restore
      out.Float(p.F("Time"));
      break;
    case 19: // sink
    case 20: // sink velocity
      out.UInt32(p.BRaw("Kill Inside"));
      CompileDomain(p.D("Domain"), out);
      break;
    case 21: // source
      CompileDomain(p.D("Domain"), out);
      CompileDomain(p.D("Velocity"), out);
      CompileDomain(p.D("Rotation"), out);
      CompileDomain(p.D("Size"), out);
      CompileDomain(p.D("Color"), out);
      out.Float(p.F("Color\\Alpha"));
      out.Float(p.F("Rate"));
      out.Float(p.F("Starting Age"));
      out.Float(p.F("Age Sigma"));
      out.Vector(MakeVec(0, 0, 0));
      out.Float(p.F("Parent Motion"));
      break;
    case 22: // speed limit
      out.Float(p.F("Min Speed"));
      out.Float(p.F("Max Speed"));
      break;
    case 23: // target color; the older runtime action has no times
      out.Vector(p.V("Color"));
      out.Float(p.F("Alpha"));
      out.Float(p.F("Scale"));
      if (a.Version != 0)
      {
        out.Float(p.F("TimeFrom"));
        out.Float(p.F("TimeTo"));
      }
      break;
    case 24: // target size
      out.Vector(p.V("Size"));
      out.Vector(p.V("Scale"));
      break;
    case 25: // target rotate
      out.Vector(p.V("Rotation"));
      out.Float(p.F("Scale"));
      break;
    case 27: // target velocity
      out.Vector(p.V("Velocity"));
      out.Float(p.F("Scale"));
      break;
    case 30: // turbulence
      out.Float(p.F("Frequency"));
      out.UInt32((UInt32)p.I("Octaves"));
      out.Float(p.F("Magnitude"));
      out.Float(p.F("Delta"));
      out.Vector(p.V("Movement"));
      break;
  }
}

} // namespace

void CompileActions(const CObjectVector<CParticleAction> &actions, CByteWriter &writer, CByteBuffer *mask)
{
  CCompiler out(writer);
  unsigned numEnabled = 0;
  FOR_VECTOR (i, actions)
    if (actions[i].Flags & 1)
      numEnabled++;
  out.UInt32(numEnabled);
  FOR_VECTOR (i, actions)
  {
    const CActionInfo *info = FindInfo(actions[i].Type);
    if ((actions[i].Flags & 1) && info)
      CompileAction(actions[i], *info, out);
  }
  if (mask)
    out.CopyMask(*mask);
}

// --- Text -------------------------------------------------------------------------------

static AString IndexedName(const char *prefix, unsigned index)
{
  char s[16];
  s[0] = (char)('0' + index / 1000 % 10);
  s[1] = (char)('0' + index / 100 % 10);
  s[2] = (char)('0' + index / 10 % 10);
  s[3] = (char)('0' + index % 10);
  s[4] = 0;
  AString name(prefix);
  name += s;
  return name;
}

static AString DomainSection(unsigned action, unsigned domain)
{
  AString name("domain_");
  name += IndexedName("action_", action);
  name += IndexedName("_", domain);
  return name;
}

static AString FormatVector(const float *v)
{
  AString s = FormatFloat(v[0]);
  s += ", ";
  s += FormatFloat(v[1]);
  s += ", ";
  s += FormatFloat(v[2]);
  return s;
}

static bool ParseVector(const AString &s, float *v)
{
  unsigned n = 0;
  int start = 0;
  for (;;)
  {
    const int comma = s.Find(',', (unsigned)start);
    AString part = s.Mid((unsigned)start, (unsigned)((comma < 0 ? (int)s.Len() : comma) - start));
    part.Trim();
    if (n == 3 || !ParseFloat(part, v[n]))
      return false;
    n++;
    if (comma < 0)
      return n == 3;
    start = comma + 1;
  }
}

void ActionToText(const CParticleAction &a, unsigned index, CTextWriter &text)
{
  const CActionInfo *info = FindInfo(a.Type);
  const CParamNames names(*info, a.Version);
  text.AddSection(IndexedName("action_", index));
  text.AddKey("action_name", a.Name);
  AString number;
  number.Add_UInt32(a.Type);
  text.AddKey("action_type", number, info->Title);
  text.AddUInt32("version", a.Version);
  number.Empty();
  number.Add_UInt32(a.Flags);
  text.AddKey("flags", number, FormatFlags(a.Flags, kActionFlags, Z7_ARRAY_SIZE(kActionFlags)));
  FOR_VECTOR (k, a.Floats)
    text.AddKey(IndexedName("flt_", k), FormatFloat(a.Floats[k]), names.Floats[k]);
  for (unsigned k = 0; k < names.Vectors.Size(); k++)
    text.AddKey(IndexedName("vec_", k), FormatVector(&a.Vectors[k * 3]), names.Vectors[k]);
  for (unsigned k = 0; k < a.Bools.Size(); k++)
  {
    AString value;
    if (a.Bools[k] <= 1)
      value = a.Bools[k] ? "on" : "off";
    else
      value.Add_UInt32(a.Bools[k]);
    text.AddKey(IndexedName("bool_", k), value, names.Bools[k]);
  }
  FOR_VECTOR (k, a.Ints)
  {
    AString value;
    if (a.Ints[k] < 0)
      value += '-';
    value.Add_UInt32(a.Ints[k] < 0 ? 0u - (UInt32)a.Ints[k] : (UInt32)a.Ints[k]);
    text.AddKey(IndexedName("int_", k), value, names.Ints[k]);
  }

  FOR_VECTOR (k, a.Domains)
  {
    const CParticleDomain &d = a.Domains[k];
    text.AddSection(DomainSection(index, k));
    AString comment = names.Domains[k];
    if (d.Type < Z7_ARRAY_SIZE(kDomainTypes))
    {
      comment += ": ";
      comment += kDomainTypes[d.Type];
    }
    number.Empty();
    number.Add_UInt32(d.Type);
    text.AddKey("type", number, comment);
    text.AddKey("v0", FormatVector(&d.V[0]));
    text.AddKey("v1", FormatVector(&d.V[3]));
    text.AddKey("v2", FormatVector(&d.V[6]));
  }
}

static bool Fail(AString &error, const AString &section, const char *message)
{
  error = "[";
  error += section;
  error += "]: ";
  error += message;
  return false;
}

static bool ParseBool(const AString &s, Byte &value)
{
  if (s.IsEqualTo_Ascii_NoCase("on") || s.IsEqualTo_Ascii_NoCase("true") || s.IsEqualTo_Ascii_NoCase("yes"))
    value = 1;
  else if (s.IsEqualTo_Ascii_NoCase("off") || s.IsEqualTo_Ascii_NoCase("false") || s.IsEqualTo_Ascii_NoCase("no"))
    value = 0;
  else
  {
    UInt32 v;
    if (!ParseUInt32(s, v) || v > 0xFF)
      return false;
    value = (Byte)v;
  }
  return true;
}

bool ActionFromText(const CText &text, unsigned index, CParticleAction &a, AString &error)
{
  const AString sectionName = IndexedName("action_", index);
  const CTextSection *section = text.FindSection(sectionName);
  if (!section)
    return Fail(error, sectionName, "missing; action_count says there are more actions");
  CSectionReader reader(*section, error);
  if (!reader.GetString("action_name", a.Name) || !reader.GetUInt32("action_type", a.Type)
      || !reader.GetUInt32("version", a.Version) || !reader.GetFlags("flags", kActionFlags, 2, a.Flags))
    return false;
  const CActionInfo *info = FindInfo(a.Type);
  if (!info)
    return Fail(error, sectionName, "unknown action_type");
  if (a.Version > 1)
    return Fail(error, sectionName, "version must be 0 or 1");
  const CParamNames names(*info, a.Version);

  a.Floats.Clear();
  a.Vectors.Clear();
  a.Domains.Clear();
  a.Ints.Clear();
  for (unsigned k = 0; k < names.Floats.Size(); k++)
  {
    float f;
    if (!reader.GetFloat(IndexedName("flt_", k), f))
      return false;
    a.Floats.Add(f);
  }
  for (unsigned k = 0; k < names.Vectors.Size(); k++)
  {
    AString s;
    float v[3];
    if (!reader.GetString(IndexedName("vec_", k), s))
      return false;
    if (!ParseVector(s, v))
      return Fail(error, sectionName, "a vec_ value must be three numbers: x, y, z");
    a.Vectors.Add(v[0]);
    a.Vectors.Add(v[1]);
    a.Vectors.Add(v[2]);
  }
  a.Bools.Alloc(names.Bools.Size());
  for (unsigned k = 0; k < names.Bools.Size(); k++)
  {
    AString s;
    if (!reader.GetString(IndexedName("bool_", k), s))
      return false;
    if (!ParseBool(s, a.Bools[k]))
      return Fail(error, sectionName, "a bool_ value must be on or off");
  }
  for (unsigned k = 0; k < names.Ints.Size(); k++)
  {
    AString s;
    Int32 v;
    if (!reader.GetString(IndexedName("int_", k), s))
      return false;
    if (!ParseInt32(s, v))
      return Fail(error, sectionName, "an int_ value must be a whole number");
    a.Ints.Add(v);
  }
  if (!reader.Finish())
    return false;

  for (unsigned k = 0; k < names.Domains.Size(); k++)
  {
    const AString domainName = DomainSection(index, k);
    const CTextSection *domainSection = text.FindSection(domainName);
    if (!domainSection)
      return Fail(error, domainName, "missing");
    CSectionReader domainReader(*domainSection, error);
    CParticleDomain &d = a.Domains.AddNew();
    if (!domainReader.GetUInt32("type", d.Type))
      return false;
    for (unsigned j = 0; j < 3; j++)
    {
      AString s;
      char key[3] = { 'v', (char)('0' + j), 0 };
      if (!domainReader.GetString(key, s))
        return false;
      if (!ParseVector(s, &d.V[j * 3]))
        return Fail(error, domainName, "v0, v1 and v2 must be three numbers: x, y, z");
    }
    if (!domainReader.Finish())
      return false;
  }
  return true;
}

bool IsActionSection(const AString &name)
{
  return name.IsPrefixedBy_Ascii_NoCase("action_") || name.IsPrefixedBy_Ascii_NoCase("domain_action_");
}

} // namespace NXr
} // namespace NArchive
