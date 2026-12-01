// XrParticleActions.h
// The actions of particle effects: as the SDK's particle editor stores them (the editor data of an
// effect), as the .pe text of the engines' loose particles, and compiled into the action list that
// the games run.

#ifndef ZIP7_INC_XR_PARTICLE_ACTIONS_H
#define ZIP7_INC_XR_PARTICLE_ACTIONS_H

#include "Common/MyBuffer.h"
#include "Common/MyString.h"
#include "Common/MyTypes.h"
#include "Common/MyVector.h"

#include "XrChunks.h"
#include "XrText.h"

namespace NArchive {
namespace NXr {

// A domain of space: its type, then three vectors of parameters.
struct CParticleDomain
{
  UInt32 Type;
  float V[9];
};

/*
  An action of the particle editor. Its parameters are those of its type, each kind sorted by
  name, as the SDK keeps them in maps: Floats in the order of the type's float names, and so on.
*/
struct CParticleAction
{
  UInt32 Type;
  UInt32 Version;  // 1; 0 in files of older SDKs, whose Target Color has two floats less
  AString Name;
  UInt32 Flags;    // 1: enabled, 2: draw
  CRecordVector<float> Floats;
  CRecordVector<float> Vectors; // three floats each
  CObjectVector<CParticleDomain> Domains;
  CByteBuffer Bools;            // one byte each
  CRecordVector<Int32> Ints;
};

// The editor data chunk: UInt32 count, then the actions. Fails on unknown types or sizes.
bool ReadEditorActions(const Byte *p, size_t size, CObjectVector<CParticleAction> &actions);
void WriteEditorActions(const CObjectVector<CParticleAction> &actions, CByteWriter &writer);

/*
  Compiles the enabled actions into the action list, as the SDK does. Fields of domains that the
  SDK left uninitialized are written as zeros; with (mask), each byte of it has the bits of the
  list's byte that the SDK defines: 0xFF for most, 0 for such fields.
*/
void CompileActions(const CObjectVector<CParticleAction> &actions, CByteWriter &writer, CByteBuffer *mask = NULL);

// The section action_NNNN of an effect's .pe text, and the domain sections that belong to it.
void ActionToText(const CParticleAction &action, unsigned index, CTextWriter &text);
bool ActionFromText(const CText &text, unsigned index, CParticleAction &action, AString &error);

// Whether (name) is the section of an action or of one of its domains, for checking sections.
bool IsActionSection(const AString &name);

} // namespace NXr
} // namespace NArchive

#endif
