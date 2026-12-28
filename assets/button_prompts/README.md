# Button prompts

Pictures of the buttons of Xbox, PlayStation and Switch controllers and of the keyboard, in the place of those of
the Wii. The setting is `button_prompts`; `src/monado/gfx_aurora/button_prompts.cpp` says which picture
replaces which texture of the game.

They are made by `build.py` from the
[Free Controller & Key Prompts](https://thoseawesomeguys.com/prompts/) of Nicolae (Xelu) Berbece, which are
in the public domain under [CC0](https://creativecommons.org/publicdomain/zero/1.0/):

```sh
python3 assets/button_prompts/build.py <unpacked directory of the prompts>
```

Each has the shape of the texture that it replaces, four times as large, because the game draws it at the
size of its own texture.

The buttons painted in the tutorials are covered with the same pictures. Where they are is in
`src/kyoshin/TutorialButtonsTables.inc`, for the English pages of the Classic Controller and the Nunchuk.
