# Working in this repo

- MANDATORY (see README, "Development workflow — 100x is mandatory"): nothing is
  built without going through the 100x system. 100x is the development workflow,
  never the product: the repo lives at `tools/100x-engineer-skill` (git submodule)
  and is installed on this machine. Run state lives in `.100x/` (git-ignored,
  never packaged). Every change needs its gates: build, tests, smoke, screenshots.
- Model jobs are solo by the owner's choice: this chat's model builds and grades
  its own work in writing (see `.100x/solo/` challenge files). Reports must say
  nobody else looked.
- Before calling a change done: build (`cmake --build build --config Release`),
  run `tmog_tests` (needs the Qt `bin` folder on PATH, e.g. `.tools/Qt/6.12.1/msvc2022_64/bin`
  on this machine; the verify ledger in `verify/` runs the same command),
  run `--smoke-gui`, and screenshot affected pages at
  1800x1156, 1200x800 and 1200x760, checking for visible page/rail scrollbars
  and clipped text. Data tables may scroll internally; pages may not.
- Never add `tools/100x-engineer-skill` or `.100x/` to CMake install rules,
  packaging recipes or release workflows. Dev tooling only, never shipped.
