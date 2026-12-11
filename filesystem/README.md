All expected files (including any in subdirectories) contained within this folder will be copied and consumed as if they are within this root `filesystem` folder.

Most files here are generated from `assets/` by the Makefile. The standard build generates:
* wav64
* font64
* sprite

Optional emulator and 64DD IPL binaries are staged under `filesystem/menu/`
only when `make all-with-bundled-emulators` is used. They are copied from the
ignored `assets/emulators/` and `assets/64ddipl/` directories and removed by
`make clean`.
