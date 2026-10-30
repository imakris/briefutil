# Remaining work

The deferred work below remains unfinished. Elective proposals require a
specific go-ahead before implementation; they are not scheduled work.

## Deferred

### Desktop workflow verification

Attended verification of PDF generation, template-directory selection, and
image import remains open. Prepare the application first and let the user
exercise these flows before automated validation.

### Generate PDFs in-process; stop driving the CLI from the GUI

The in-process generation change is deferred because it cannot be gated by
the headless test suite — the GUI generation path
is only verifiable by running the desktop app — and because it introduces
threading and removes currently-tested code. Do it in an attended session where
the app can be launched and observed.

**Current state.** `Proxy::make_pdf` (`briefutil/app/proxy.cpp`) generates a PDF by:

1. resolving the path to the companion `briefutil_cli` executable,
2. writing the recipient and body to temporary files,
3. launching `briefutil_cli` through `QProcess` with a 300 s timeout,
4. scraping the produced PDF path out of stdout via
   `briefutil_pdf_path_from_cli_stdout` (`briefutil/app/cli_output.cpp`),
5. opening the file.

The build also deploys a copy of the CLI next to the GUI through the
`briefutil_cli_companion` target (`briefutil/app/CMakeLists.txt`).

The core already exposes the in-process API the GUI needs:

```cpp
// briefutil/core/include/briefutil/brief_service.h
briefutil::Generation_result
briefutil::generate_brief_pdf(const briefutil::Generation_request& request);
```

**Target.** The GUI builds a `Generation_request` from its own state and calls
`generate_brief_pdf` directly, off the UI thread.

**Work.**

- Build a `Generation_request` from `Proxy` state: profile snapshot, recipient,
  subject, body, `output_dir`/`output_path`, `overwrite_output`, theme +
  typography, layout, and date. (The GUI currently passes no date, so the
  service defaults to today; preserve that unless date input is added.)
- Run `generate_brief_pdf` on a worker (a `QThread` worker object, or
  `QtConcurrent::run` + `QFutureWatcher`). Marshal the result back to the UI
  thread and emit `pdf_generated(bool, QString)`, mapping
  `Generation_result_code` to a clear user-facing message. The structured result
  removes the need to parse human-readable text.
- Open the produced PDF with the existing `QDesktopServices` path.
- **Delete** the now-dead glue in the same change (governance: dead-code sweep):
  - `briefutil/app/cli_output.h`, `briefutil/app/cli_output.cpp`
  - the `briefutil_cli_companion` target and its `add_dependencies` in
    `briefutil/app/CMakeLists.txt`
  - the temp-file plumbing (`write_utf8_temp_file` and friends) and the
    `QProcess` timeout in `briefutil/app/proxy.cpp`
  - `briefutil/tests/test_cli_output.cpp` plus its `add_test`, `target_sources`,
    `target_include_directories`, and `check`-target entries in
    `briefutil/tests/CMakeLists.txt`
- Keep `briefutil/cli/main.cpp` as a thin frontend over `generate_brief_pdf` (unchanged).
  After this change both frontends share one generator.

**Risks.**

- Threading correctness: Qt object thread affinity, cross-thread signal/slot
  connections, worker lifecycle. These compile cleanly but fail at runtime, so
  the app must be run to verify.
- Confirm `generate_brief_pdf` and the mark2haru render path are safe to call
  off the main thread. Each letter now owns the `Pdf_measurement` it is laid
  out and rendered with, so two concurrent generations share no font metrics;
  what remains is that a single `Pdf_measurement` must not be used from two
  threads at once, because the font faces memoise glyph lookups inside their
  const measurement calls. Publishing the output file is already serialized per
  output target by an interprocess lock, and each run stages into a uniquely
  named file.

**Acceptance.**

- Prepare the GUI build for attended user testing. The user generates a PDF,
  confirms it opens and matches CLI output, and checks errors such as existing
  output without `--force` and invalid font configuration. Confirm no companion
  CLI binary is required at runtime.
- After the interactive phase, run the full `ctest` suite without the removed
  `test_cli_output` target.

## Elective (need a go-ahead before churning)

These are valid observations but design/quality preferences. They are larger
churn for stylistic or architectural benefit; confirm which are wanted.

### Unify the public namespace

Move the core model types into `namespace briefutil` (it is currently mixed:
`brief_service.h` is namespaced, the rest are global). Affected headers:
`document_model.h`, `letter_builder.h`, `letter_layout_spec.h`, `localization.h`,
`pdf_measurement.h`, `pdf_renderer.h`, `sender_profile.h`,
`sender_profile_schema.h`, `typography_config.h`. Update all consumers (app, cli,
tests). No compatibility aliases (house rule: one canonical way). Mechanical but
sweeping; land as one isolated commit; build-gateable.

### Table-driven CLI parser

`briefutil/cli/main.cpp` uses a manual `if/else` parser. Convert to a table of
`{name, takes_value, apply}` entries or `QCommandLineParser`, centralising
help/validation. Gateable via `test_cli`. (Note: the CLI has no `--date` option
today; if date support is wanted, add it here.)

### Document-level text-measurement cache

`layout_runs` (`briefutil/core/src/rich_text_layout.cpp`) caches word widths per paragraph
only. Hoist it into a per-generation measurement context keyed by
(font, size, style, text) so repeated words and table-cell text are not
re-measured across the document. Performance; needs care; gateable. Pairs well
with a shared per-generation measurement/typography/layout context threaded
through `build_letter` and the renderer.

### Hide seed data behind a function

`briefutil/core/include/briefutil/default_profiles.h` exposes default-profile JSON as
public inline `const char*` constants. Move it behind a function (e.g.
`std::span<const Default_profile> default_profiles()`) so seed data is not part
of the public surface.

### QML consolidation

Consolidate remaining duplicated theme and form controls across
`briefutil/app/qml/main.qml`, `SettingsWindow.qml`, and
`SenderProfileWindow.qml` to remove duplicated styling. Optionally migrate the
many `Q_INVOKABLE` getters/setters on `Proxy` to `Q_PROPERTY` (+ `NOTIFY`) or a
`SettingsModel`, and reduce autosave churn in `SenderProfileWindow.qml`
(longer debounce / suspend the watcher during self-initiated writes).

### Profile editing as a C++ model

Move profile form state, autosave, validation, and id/rename management out of
`SenderProfileWindow.qml` into C++ (`ProfileRepository` + `ProfileEditorModel`),
leaving the QML declarative. Larger refactor.

### Schema-driven profiles

Extend `sender_profile_schema.h` into the single source of truth that drives
JSON load/save, the QML form, CLI validation, docs, and tests, so adding a
profile field is a one-place change.

### Larger layout abstraction (optional rewrite)

An optional uniform `Layout_box` protocol
(Paragraph/Heading/List/Table/Image/Signature/Footer/Rule) and reusable
primitives (LineBreaker, BlockLayouter, PageCursor, TableLayouter,
FooterLayouter, ClosingLayouter) could reduce special-casing in
`rich_text_layout.cpp`. Worthwhile only if more Markdown/layout features are
planned.

### Documentation set

Possible specialized references include
`ARCHITECTURE.md`, `DOCUMENT_MODEL.md`, `PROFILE_SCHEMA.md`,
`LAYOUT_AND_MARKDOWN.md`, `FONT_AND_TEXT.md`, and `TESTING.md`, plus
header-level contract comments on `Generation_request`,
`Generation_result`, `Sender_profile`, `letter_layout_spec_t`, `Layout_result`,
and `render_pdf`.

---

## Existing decisions

- **Keep the mark2haru dependency on master.** mark2haru serves briefutil (its
  primary consumer) and the two are co-developed.
  briefutil's `FetchContent_Declare(mark2haru ... GIT_TAG master)` is
  intentional and must keep tracking `master`; it is never pinned. Locally,
  builds use the sibling checkout via `BRIEFUTIL_MARK2HARU_SOURCE_DIR`.
- **Accept blank recipients.** Explicit empty recipients are supported.
- **Normalize profile languages.** `normalize_language` maps unknown values
  to `en` at generation time.
