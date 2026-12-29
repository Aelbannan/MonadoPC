#pragma once

class CScn;

// PC version. The setting background_blur: what is behind the characters gets softer while a cutscene shows a face up
// close. Everything up to the farthest of the faces that are large in the picture stays sharp.
namespace background_blur {

// Every frame, whether a cutscene runs.
void setCutscene(bool isRunning);

// Once the picture of the scene is complete, before the menus and subtitles.
void draw(CScn* scene);

} // namespace background_blur
