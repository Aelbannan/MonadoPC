#pragma once

#include <types.h>

#include "monolib/mpfsys/MPFDrawBillboard.hpp"

namespace mpfsys {

// PC version. Whether the data of a billboard, crossed or layered ones too, is for a plant and not for mist or light.
bool isSolidBillboard(const void* billboard);

// Draws billboards with two textures: the second is added to the first.
class MPFDrawBillLayTex : public MPFDrawBillboard {
public:
    static MPFDrawBillLayTex* getInstance();

    virtual void draw(void* data, void* list);
    virtual void drawPaired(void* data, void* list);
};

} // namespace mpfsys
