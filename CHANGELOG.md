# Unreleased

- Add `resolveFontSync({ name, weight, italic })` to look up an installed font by family or PostScript name. Unknown names return `null`.
- Return `faceIndex` for fonts on Windows and Linux when available. Add TypeScript declarations for `faceIndex`, `localizedName`, and `enName`.
- Match localized family names and weights such as Light, Semibold, and Black on Windows while preserving the requested font width.
- Correct the mapping between weight 900 and Fontconfig's Black weight on Linux.
- Fix native memory management in font queries and release leaked CoreText objects during font substitution on macOS.

# 0.6.8

- add electron 45 support

# 0.6.7

- add electron 43 44 support

# 0.6.6

- add node 26 support

# 0.6.5

- add electron 42 support

# 0.6.4

- add electron 41 support

# 0.6.3

- add electron 40 support

# 0.6.2

- add electron 39 support

# 0.6.1

- fix prebuild match

# 0.6.0

- fix electron prebuild
- suppore node 24, electron 38 prebuild

# 0.5.0

1. support electron 36,37 prebuild
2. support Linux on arm
3. use Node 22

# 0.4.0

1. support electron 34,35 prebuild
