#pragma once

class CScnItemModel;

// Party members have a second, more detailed face for the cutscenes. With the setting detailed_faces they wear it all the
// time. For the PC version only.
namespace cf {
namespace detailed_faces {

// Every frame, for a model that may be the head of a party member with its other parts attached; can be null. Puts the
// face on or takes it off, as the setting says. The first time it only starts to read the file.
void update(CScnItemModel* head);

} // namespace detailed_faces
} // namespace cf
