# FatFs R0.16

Official ChaN source archive: <https://elm-chan.org/fsw/ff/arc/ff16.zip>.

Archive SHA-256: `99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e`.

The retained upstream files are byte-for-byte copies. The SDK supplies its own
configuration and disk adapter in `middleware/fatfs`. The upstream configuration
template (`source/ffconf.h` in the archive) is preserved as `ffconf.upstream.txt`
so it cannot take precedence over the SDK configuration in a quoted include.
The upstream sample disk/OS glue, optional Unicode tables and documentation
are not used by the SDK and are not vendored.

| File | SHA-256 |
| --- | --- |
| `LICENSE.txt` | `2576183a3e1c2d2f4b3628a7ef93c2f937879698abdd6d554dd718e79062e079` |
| `ffconf.upstream.txt` | `202a7321066873fb3fa8c6ca83eba2b5964a091c366962f87ebd86332652430a` |
| `source/00history.txt` | `f3645300ebcebcd7a7e0c35035133db697e325d0ad163a549b5ec943f6688883` |
| `source/00readme.txt` | `f8e4cd3036f8ac35956dd8d105a519a388306b9190e121bb936b1599c6bda564` |
| `source/diskio.h` | `1c2b29f53e061c55d43b2e412c3a61320b2621bac7561a05e275514baa44785a` |
| `source/ff.c` | `dbeae3d7d22dbc070983e31af897fa5e43d29c726a0a240fe9589ffe2ec0ef1e` |
| `source/ff.h` | `42920ae4d6080bfc2a72d92a9969b5e94eeaff070e5e71d90da9ab6d7d8e158e` |
