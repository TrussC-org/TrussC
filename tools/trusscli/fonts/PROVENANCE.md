# Hub font provenance

The Hub (`tools/trusscli/`) embeds Latin subsets of two OFL fonts. Each subset was made from an upstream release archive with fonttools 4.60.2 `pyftsubset`. The license files are copied unchanged from the same archives.

## Inter

- Inter release tag: `v4.1`
- Archive: https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
- Archive SHA-256: `9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e`
- Source files in the archive: `extras/ttf/Inter-Regular.ttf`, `extras/ttf/Inter-SemiBold.ttf` (static TTF; font version 4.001)
- License: `Inter-LICENSE.txt` (the archive's `LICENSE.txt`)

## JetBrains Mono

- JetBrains Mono release tag: `v2.304`
- Archive: https://github.com/JetBrains/JetBrainsMono/releases/download/v2.304/JetBrainsMono-2.304.zip
- Archive SHA-256: `6f6376c6ed2960ea8a963cd7387ec9d76e3f629125bc33d1fdcd7eb7012f7bbf`
- Source files in the archive: `fonts/ttf/JetBrainsMono-Regular.ttf`, `fonts/ttf/JetBrainsMono-Medium.ttf`
- License: `JetBrainsMono-OFL.txt` (the archive's `OFL.txt`)

## Subset command

The same command was run for all four files:

```sh
U="U+0020-007E,U+00A0-00FF,U+0131,U+0152-0153,U+2013-2014,U+2018-201E,U+2022,U+2026,U+2030,U+2039-203A,U+20AC,U+2122,U+2190-2193,U+2212,U+2215,U+2248,U+2260,U+2264-2265,U+25B2-25BC,U+2713"
pyftsubset "$f" --unicodes="$U" --layout-features='kern,liga,calt,tnum' --no-hinting --desubroutinize --output-file="sub/$(basename "$f")"
```

## Output SHA-256

| File | SHA-256 |
|------|---------|
| `Inter-Regular.ttf` | `e2c374a0a0c87711d5a3e1fa04bc2b0301746b0c13eaaf862c911c9317fce570` |
| `Inter-SemiBold.ttf` | `226ded53feb82737cf7f08cad9ecc0d027e494f3211bbea52e94ecd697d8ca9e` |
| `JetBrainsMono-Regular.ttf` | `0d3218b82515d17d784f1760cc323c8682994a26eab72b2ef4abe99303861f2f` |
| `JetBrainsMono-Medium.ttf` | `aa17c581fcab19bb860e7bf57818db7c9dc094bba86f9ecaa8e42e292f07acfa` |
