# Contributing to A1Edit

Thanks for helping. Bug reports, fixes, features, translations and
testing on real footage all move A1Edit forward.

## Before you start

- **Bugs:** search the [issues](https://github.com/panelab/a1edit/issues)
  first, then open one with the bug template. A short clip or project that
  shows the problem helps most.
- **Features:** open an issue before a large change, so we can agree on the
  behaviour first. A1Edit follows Premiere Pro's workflow: where Premiere has
  a feature, match how it behaves there. `docs/premiere-features.md` and
  `docs/todo.md` list what's done and what isn't.
- **Security problems:** don't open a public issue; see [SECURITY.md](SECURITY.md).

## Building

You need Qt 6.9 or newer (Qt Quick, Multimedia, Shader Tools), FFmpeg 6 or
newer with its development files, and a C++20 compiler.

On Linux, with qmake:

```sh
bin/build        # build/a1edit
bin/test         # unit tests
bin/uitest-fast  # scripted UI tests under Xvfb
```

On any platform, with CMake:

```sh
cmake -S . -B build-cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake
ctest --test-dir build-cmake --output-on-failure
```

Packaging scripts: `bin/package-linux.sh` (AppImage and .deb),
`bin/package-macos.sh` (.dmg) and `bin/package-windows.ps1` (installer and .zip).

## Making a change

1. Fork the repo and branch from `master`.
2. Keep the change focused: one feature or fix per pull request.
3. Add a test. Logic goes in `tests/a1edit_tests.cpp`; interface behaviour
   goes in a scripted UI test in `tests/ui/` (see the existing JSON files).
4. Run the unit tests and the UI tests that touch your area.
5. Open a pull request and fill in the template. CI builds and tests on
   Linux, Windows and macOS.

## Code style

- C++20 and Qt 6. Follow the style of the surrounding code: 4-space
  indents, `camelCase` for functions and members, `m_` prefixes on private
  fields in QObject classes.
- Timeline changes go through `edit()` / `editWith()` so they can be
  undone, and multi-step gestures through `beginGesture()` / `endGesture()`.
- User-facing strings are wrapped in `qsTr()` (QML) or `tr()` (C++), so they
  can be translated. After adding strings, run `bin/i18n-extract`.
- Comments explain *why*, in plain sentences.

## Translations

Translations live in `src/i18n/<language>.json`. To add a language, copy an
existing file, translate the values and open a pull request.

## Commit messages

Use a short summary line in the imperative or descriptive form ("Mixer:
Safe During Write"), then a blank line and any detail the diff doesn't
make obvious.

## License

By contributing, you agree that your contributions are licensed under the
[MIT License](LICENSE).
