#pragma once

// PC version. With the setting smooth_models the triangles of characters, enemies and objects bulge like the round thing
// that they stand for. In the model of the map only rings become round, like in ../lod/CurvedObjects.hpp.

#include <types.h>

class CScn;
class CScnItemModelNw4r;

namespace curved_models {

// Once for every model that exists, and when it ends: until then its resource stays in memory.
void add(const CScnItemModelNw4r* model);
void remove(const CScnItemModelNw4r* model);

// For a model that is lit as a character: gets its curves ready in the background, so that they are there when it is first
// drawn. Without this the work only begins then.
void expectCharacter(const CScnItemModelNw4r* model);

// Before a model is drawn, for whatever view: the closer it is to the camera of the scene, the finer it gets.
// `isPicture` is false for shadows and reflections, which also show what is behind the camera.
void prepare(CScn* scene, CScnItemModelNw4r* model, bool isPicture = true);

} // namespace curved_models
