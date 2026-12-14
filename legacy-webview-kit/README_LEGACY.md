# graphix — Legacy PS5 WebView Kit (`GRFX00001`)

Archived copy of the original PS5 `deeplinkUri` WebView build (`GRFX00001`) + background HTTP/H.264 daemon (`graphix.elf` / `install_grfx_tile.elf`).

Replaced by the self-contained native PS5 app in `../ps5-native/` (`PPSA99420`), which bundles its own `eboot.bin`, native `libSceAudioOut` looping BGM, built-in local HTTP server (`127.0.0.1:3740`), PS5 font/media/LiveShell APIs, and `web/` UI assets directly inside `/data/homebrew/PPSA99420/`.

> Note: `graphix.elf` from this kit is still kept in Payload Manager as the optional H.264 `.mp4` encoding service on `127.0.0.1:3738`.
