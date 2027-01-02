#pragma once

// The calls into Aurora that need its own headers, in plain types. Neither the
// game's SDK headers nor Aurora's are visible here: they declare the same names.

#include "../../../include/monado/distance_fog.hpp"
#include "../../../include/monado/lamp_view.hpp"
#include "../../../include/monado/shadow_view.hpp"
#include "../../../include/monado/water_view.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace monado {
namespace aurora_host {

// --- Frames. Only for the thread that runs the window. ---

// Tells Aurora which shaders the settings need, so that it compiles them in advance. Once before
// aurora_initialize too: when it starts, Aurora deletes compiled shaders that nothing asked for.
void requestShaders();

// Once, after aurora_initialize: the size of the window in pixels, and the directory for the
// user's files, with a separator at its end or null.
void start(uint32_t windowWidth, uint32_t windowHeight, const char* userDir);
// Also handles the hotkeys: F1 opens and closes the settings, F11 switches to fullscreen and back,
// F9 starts and stops a video, F12 takes a screenshot. Changed settings take effect here, between two frames.
// False once the user asked to close the window.
bool pollEvents();
// False while there is nothing to draw to.
bool beginFrame();
void endFrame();
bool isFrameSkipped();
// True shows black in place of the picture, from the end of this frame on. The picture itself
// stays, and is back with false. The user interface is shown either way.
void setBlack(bool black);
// True while the game does not keep to the speed of the Wii. VSync is off then whatever the setting says, since it
// would hold up the game, and the window shows fewer pictures while a script records.
void setFastForward(bool fastForward);
// After the last frame. Also saves the settings.
void shutdown();
[[noreturn]] void shutdownAndExit(int code);

// Takes a GXRenderModeObj.
void configureVideo(const void* renderMode);

// For screenshot::capture, which copyDisplay calls once the picture is complete.
void setScreenshotFrame(uint32_t frame, uint32_t frameLimit);
// The next picture, without the user interface, as with F12.
void requestScreenshot();
// Once a frame: saves the pictures that have arrived from the GPU.
void saveScreenshots();

// In pixels: the window, and the picture that the game draws for it (resolution_scale).
struct PictureSize {
    uint32_t windowWidth, windowHeight;
    uint32_t width, height;
};
PictureSize getPictureSize();

// Starts a video of the game's picture and sound, or completes the one that runs. As with F9.
void toggleRecording();
// For the test RPC: a video in `path`. Without `sound` its time is that of the game, see
// recording::TimeSource::Frames. 0 and null stand for the player's settings. Returns an error, or an
// empty string.
std::string startRecording(const std::string& path, int height, const bool* highQuality, bool sound);
// The video ends here. After that finishRecording once a frame until it returns true: it gets the last
// pictures and completes the file.
void holdRecording();
bool finishRecording();
void stopRecording();
// Where they go. Empty if there is no directory for the user's files.
std::string getRecordingDir();

bool isFullscreen();
// Takes effect with the next pollEvents.
void requestFullscreen(bool fullscreen);
// Whether an SDL_Scancode is a host hotkey handled by aurora_host (F1, F9, F11, F12).
bool isHostHotkey(int scancode);

// --- Texture packs ---

// Where the files are looked for. Empty if there is no directory for the user's files.
std::string getTexturePackDir();
// How many textures the loaded packs replace.
size_t getTexturePackSize();
// Reads the directory again, with the next pollEvents.
void requestTexturePackReload();

// --- Graphics FIFO ---

void write8(uint8_t value);
void write16(uint16_t value);
void write32(uint32_t value);
void beginDraw(uint8_t opcode, uint16_t vertexCount);
// Also gives the picture its shape in the window (aspect_ratio), and takes the screenshots and videos.
void copyDisplay(void* xfb, bool clear);

// Of what is drawn so far, if the setting is on. The projection is [0][0], [1][1], [2][2] and [2][3] of
// the one that it was drawn with, and the rectangle its viewport.
void drawAmbientOcclusion(const float (&projection)[4], float x, float y, float width, float height);

// The glow around the lines of energy on Mechon with a face, if any have been drawn.
void drawEnergyLines(const float (&projection)[4], float x, float y, float width, float height);

// Haze over what is far away, of what is drawn so far. The parameters are as above.
void drawPaintedDistance(const float (&projection)[4], float x, float y, float width, float height,
                         const DistanceFog& fog);

// Blends the blades of grass far away into soft patches, for soft_far_grass. Before the other effects of a scene, once
// the plants are marked. The parameters are as above.
void softenFarGrass(const float (&projection)[4], float x, float y, float width, float height);

// See ml::gpHostBlurBackground.
void blurBackground(const float (&projection)[4], float x, float y, float width, float height, float sharpEnd,
                    float strength);

// See ml::SceneryLampHost. The first five parameters of the second are as above.
void getLampFactors(const void* light, Lamp& lamp);
void drawSceneryLamps(const float (&projection)[4], float x, float y, float width, float height,
                      const LampView& view);

// The first five parameters are as above. The first question of a scene that has lamps.
bool areLampsInView(const float (&projection)[4], float x, float y, float width, float height, const LampView& view);
bool takeLampPicture();
bool beginLampShadow();
void endLampShadow(uint32_t layer);

// See monolib/scn/SmallPicture.hpp.
bool beginSmallPicture(uint16_t width, uint16_t height);
void endSmallPicture();

// See ml::PlantMarkHost.
bool beginPlantMarks();
void endPlantMarks();
void forgetPlantMarks();

// See ml::gpHostDrawWater.
bool drawWater(const float (&projection)[4], float x, float y, float width, float height,
               const WaterView* kinds, uint32_t kindCount, const WaterPoint* points, uint32_t count,
               uint64_t pointsRevision);

// See ml::gpHostBeginMirror. The size is that of the picture in the frame buffer of the game.
bool beginWaterMirror(float width, float height, const WaterMirror& mirror);
void endWaterMirror();

void forgetWaterPicture();
// See ml::gpHostDrawMist.
void drawMist();

// See ml::SceneryShadowHost.
void startSceneryShadowScene();
bool beginNearSceneryShadows();
bool beginFarSceneryShadows();
bool endSceneryShadows(const float (&projection)[4], float x, float y, float width, float height,
                       const SceneryShadowView& view);
// See ml::ShadowMapHost. The first five of endShadowMaps are as above.
bool beginFarShadowMap();
bool beginNearShadowMap();
void endShadowMaps(const float (&projection)[4], float x, float y, float width, float height,
                   const ShadowView& view);

// Of what is drawn so far, if the setting is on. The parameters are as above.
void antiAlias(const float (&projection)[4], float x, float y, float width, float height);

// See ml::gpHostFinishPicture.
void finishPicture(float x, float y, float width, float height);

// How much of the memory for vertices, indices and such the last frames have used at most, from 0 to 1.
float getDrawBufferShare();
// The highest one since the last call.
float takeDrawBufferPeak();
// Makes that memory large enough for a picture of each of these players, from the next frame on.
void reserveDrawBuffers(uint32_t players);

void setArray(uint32_t attr, const void* data, uint32_t size, uint8_t stride, bool littleEndian);
void setDrawsBlocking(bool blocking);
// See button_prompts::useOf.
void useButtonsOf(int player);
// See monolib/scn/ModelLighting.hpp.
// See monolib/scn/CurvedModelsHost.hpp.
void appendCurvedTriangles(std::vector<uint8_t>& list, uint32_t format, const std::vector<uint8_t>& vertices,
                           const std::vector<uint32_t>& curves, const std::vector<uint32_t>& moves, uint32_t count);
bool setCurveBulge(float share);
void appendCurveSteps(std::vector<uint8_t>& list);
uint8_t findCurveSteps(float share);

void setModelLighting(bool isModel, bool isOfMetal, bool isScenery, bool hasEnergyLines);

// See monolib/scn/ModelLighting.hpp.
void setDullBall(float x, float y, float z, float radius);

// See monolib/scn/Surroundings.hpp.
bool beginSurroundings(int side, bool isNew);
bool endSurroundings();
void showSurroundings(const float (*toWorld)[3]);
void setViewUp(float x, float y, float z);
void setFog(uint32_t type, float startZ, float endZ, float nearZ, float farZ,
            const uint8_t (&rgba)[4]);

// --- Textures ---

struct Texture {
    const void* image;
    uint32_t tlut;
    uint32_t format;
    uint16_t width, height;
    uint8_t wrapS, wrapT;
    uint8_t minFilter, magFilter;
    float minLod, maxLod, lodBias;
    uint8_t anisotropy;
    bool mipmap, biasClamp, edgeLod;
};

// An Aurora texture object is an identity: Aurora keeps what it uploaded for one
// until the object changes. `key` identifies the description (it is compared,
// not dereferenced later), so that equal descriptions share an object.
void loadTexture(const uint32_t (&key)[7], const Texture& texture, uint32_t map);
void loadTlut(const void* data, uint32_t format, uint16_t entries, uint32_t slot);
// Texture memory may have changed: the next loads get new objects.
void invalidateTextures();

// --- Wii Remotes ---

void initPads();
bool isPadConnected(int32_t chan);
// Writes up to `count` samples, `stride` bytes apart. Returns their number.
int32_t readPad(int32_t chan, void* samples, size_t stride, int32_t count);
bool isPhysicalR3Held(int32_t chan);
bool isPhysicalL3Held(int32_t chan);

} // namespace aurora_host
} // namespace monado
