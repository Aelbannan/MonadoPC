# Friendly Slime

`friendly_slime.brres` is the model that the Arachnophobia Mode of Enhanced profiles shows in the place of Arachnos and
Antols. It is a file of the kind that the game itself has (MDL0 version 11, TEX0 version 3), and the game's own library,
`nw4r::g3d`, draws it. CMake puts it into the program (`cmake/embed_slime_model.cmake`), so nothing has to be installed.

It is made by `build.py`, which needs Python 3 with NumPy and nothing of the game:

```sh
python3 assets/arachnophobia/build.py          # writes friendly_slime.brres
python3 assets/arachnophobia/build.py --check  # fails if the file is not what the script makes
```

`build.py` has the shape, the pictures and the materials. `brres.py` writes them in the format of the file.

## Who does what

- `libs/monolib/src/scn/SlimeMotion.cpp` decides how the slime moves: springs, steps, blinking, mood.
- `SlimeRig.cpp` turns that into a matrix for each bone.
- `FriendlySlime.cpp` gives the matrices, colors, hat and face of each enemy to `nw4r::g3d`. It changes nothing in the file.

## Bones

| Bone | Moves |
| --- | --- |
| `root` | the whole slime: y is up from the ground, z ahead |
| `body`, `tip` | the jelly. The vertices between them have a share of both, so the top lags behind smoothly |
| `face`, `face_tip` | the same as `body` and `tip`. Apart, because the face is drawn a little nearer to the camera |
| `foot_L`, `foot_R`, `hand_L`, `hand_R` | the limbs. The legs have a share of the foot and of the body |
| `hat`, `leaf_L`, `leaf_R` | the crown and the two leaves |
| `show_drop`, `show_leaves`, `show_crown` | nothing. Each makes the meshes of a hat visible: one of them is shown |

The program finds the bones by these names and sets each in the space of the model. An animation (CHR0) has no effect.

## Meshes and materials

`body`, `feet`, `cheeks`, `eyes` and `mouth` are always there. `top_drop` is for Arachnos, `top_leaves` and `leaves` for
Antols, `top_crown` and `crown` for the Queen and the King.

The colors of an enemy are in `getLook()` in `FriendlySlime.cpp` and replace those of the material, so one file is enough
for all of them. The **vertex colors of the skin, feet, leaves and crown are therefore no colors** but shares:

| | Share of |
| --- | --- |
| red | color register 1, over color register 0 |
| green | color register 2 |
| blue | constant 0 |
| alpha | light that gets there (ambient occlusion) |

Constant 1 is the light that shines through the jelly and constant 2 that at its rim. The alpha of color register 0 is how
opaque the slime is.

The textures of the face are no colors either: red, green and blue are shares of constants 0, 1 and 2, and alpha is where
something is. Constant 3 is how far one cell has faded to the next.

| Texture | Content |
| --- | --- |
| `slime_skin` | brush strokes on everything but the face |
| `slime_rim` | light from behind around the edges, by the normal |
| `slime_eyes` | 2 x 4 cells: open, half serious, serious, half closed, the same serious, closed, the same serious, knocked out |
| `slime_mouth` | 2 x 4 cells: smile, serious, knocked out, and four that are more and more open |
| `slime_cheek` | a soft spot |

The cells go from left to right and then down. The program moves the two texture matrices of `eyes` and `mouth` to them.

## Changes

Change `build.py` and run it, build the game, and run `test_slime_model`. It checks that the file has all that the program
needs.

The file follows the format that BrawlCrate and RiiStudio edit, but it has not been tried in them yet. The names of the
bones, materials and textures, the cells and the meaning of the colors have to stay. `build.py` knows nothing of such a
change: it overwrites the file, and `--check` fails.
