# SQLon

A native SQL editor written in C for Windows, Linux and macOS, inspired by 
Microsoft SQL Server Management Studio and VS Code: object explorer, tabbed query
editors with syntax colouring and completion, results grids, messages panels. 
Compatible with Microsoft SQL Server (all versions), and SQLite. 
No embedded browser/webview for low latency/minimum resource usage.

## Highlights

* SQL editor with catalog/syntax-aware completion/linting, object explorer,
  results grid with sort and paging, script generation.
* Very fast load time
* Portable static, self-contained executable per platform; no runtime dependencies.
  Fonts and icons are embedded in the binary, subset, deflated and checksummed.
* Cross-platform: Direct3D 11 on Windows (WARP as the software fallback),
  OpenGL 3.3 on Linux, the Cocoa/NSOpenGL path on macOS.
* Supports all SQL Server versions without external dll dependencies
* Supports TLS encryption with SQL Server
* SQLite built in; 
* Stores connections and restores unsaved document tabs automatically
* GPU accelerated custom UI with transition animations and dark/clear themes

![window](./res/SQLon01.gif)

[Prebuilt binaries](https://github.com/andre-barata/sqlon/releases)
 * Windows ([x64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-windows-x64.exe) / [arm64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-windows-arm64.exe))
 * Linux ([x64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-linux-x64) / [arm64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-linux-arm64))
 * MacOS ([x64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-macos-x64) / [arm64](https://github.com/andre-barata/SQLon/releases/download/untagged-3ea0e63deb2abe57d5cc/sqlon-macos-arm64))

## Build

```
make sqlon       # the desktop binary (Linux); make windows-tds for the .exe
make test        # unit suites, glyph digests, dead-code gate
make session     # the scripted UI session against the tracked pixel baseline
```

One build directory per target triple (`build/<os>-<arch>/`, e.g.
`build/linux-x64/`), holding every configuration of that triple side by side;
`make clean` removes `build/`. The full target list, the Windows
and macOS cross-builds, and the static SQL Server backend are in
[DOC.md](DOC.md) under *Building*.

## Use

`make sqlon` then open a query window, or pass a `.sql` file or a SQLite
database as an argument. The connect dialog reaches SQLite files and SQL Server
instances (SQL or Windows authentication, encryption off/request/require);
saved connections live in a plain-text file that never contains a password.
The detailed surface - menus, explorer, grid, TDS behaviour, testing policy -
is documented in [DOC.md](DOC.md) and the per-library READMEs under `libs/`.

## License

zlib License - see [LICENSE](LICENSE). Repository:
[github.com/andre-barata/sqlon](https://github.com/andre-barata/sqlon).
