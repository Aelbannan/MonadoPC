#pragma once

// PC version. With the setting smooth_models the round steps, platforms and pillars of a map, which are made of few
// straight sides, become round. Everything else stays as it is. This is for what the LODManager draws, and
// ../scn/CurvedModels.hpp for the model of the map.

#include "monolib/lod/LODManager.hpp"

#include <vector>

class CScn;

namespace LOD {

struct LodBatchCommand;

namespace curved_objects {

// Before draws for whatever view: the closer something is to the camera of the scene, the finer it gets.
void setScene(CScn* scene);

// What to draw in place of a display list of the object that is drawn now, or null.
const std::vector<LODManager::ListPart>* find(LodDrawObject* object, const LodBatchCommand& batch);

// Objects in this memory are gone, or there are others.
void forget(const void* from, size_t size);
void forgetAll();

} // namespace curved_objects
} // namespace LOD
