# PSP AOT: semantic JSON project and native executable pipeline

## Goal

Turn the current experimental block-oriented AOT path into a per-game, editable native recompilation project. The JSON file is the canonical, versioned description of the analyzed PSP executable and its editable semantics. It is not itself machine code: the build pipeline consumes it together with typed Allegrex IR and generated source to produce a host-native module that PPSSPP can load.

The deliverable remains PPSSPP. Do not create a second emulator, replace the PPSSPP GPU, or require a separate game APK.

## Core architecture

1. **Input and identity**
   - Analyze the executable modules already loaded by PPSSPP: EBOOT/ELF and PRX modules, including dynamically loaded overlays when they become visible.
   - Record Game ID, region/version where known, module name, load base, executable hash, code/data ranges, relocations, imports/exports and source provenance.
   - Re-analyze modified executables. A change in code hash invalidates only affected analysis and generated functions.

2. **PSPRecomp integration**
   - Use [sp00nznet/psprecomp](https://github.com/sp00nznet/psprecomp) as the reference static Allegrex/MIPS analyzer and C emitter. Reuse only individually verified compatible analysis/decoder/emitter pieces behind a PPSSPP adapter; do not import its standalone runtime or mix it with unrelated PSP recompilation projects.
   - Reuse its ELF/PRX, Allegrex analysis and code-generation capabilities where compatible; do not import its standalone game host as a second PSP runtime.
   - Keep PPSSPP authoritative for guest memory, MIPS state, HLE/kernel services, scheduling, timing, interrupts, I/O, audio, input, save states and the GE/GPU pipeline. Recompiled game functions call these existing PPSSPP systems when required; do not attempt to recompile the PSP operating environment or replace the renderer.
   - Audit file-level licenses and profile dependencies before vendoring any source. The framework is MIT, but profile dependencies may have separate notices/terms.
   - Avoid forcing PSPRecomp's C++20 requirements into PPSSPP's C++17 core. Prefer a separately built developer-side analysis/codegen tool or a narrow, explicitly compatible adapter.

3. **Canonical semantic project**
   - Export a versioned `project.json` for humans and tools.
   - Store exact guest instructions and typed IR in stable per-function records or sidecar files; do not make JSON the only storage for large binary payloads.
   - Keep names, labels and behavior tags separate from facts discovered by the analyzer.
   - Every inferred meaning must carry evidence, confidence and a review state. Unknown functions remain unknown; never invent labels such as `player_health`.
   - User annotations and edits must survive re-analysis when their stable function identity and source hash still match. If code changes, mark the annotation stale instead of silently attaching it to a different function.

4. **Editable native source and build**
   - Generate one or more editable C/C++ translation units from typed IR.
   - Keep a clean generated baseline separate from user-edited source, so re-export never overwrites modifications.
   - Build a host-specific module (Android ARM64, desktop x86-64, etc.) from the edited source.
   - The package contains the JSON manifest, IR/source, build metadata and native module. Native binaries are architecture-specific and are never treated as portable across ABIs.
   - JSON edits are not executed directly. They must pass schema validation, semantic validation, translation, compilation and module identity checks.

5. **Runtime dispatch and fallback**
   - PPSSPP validates Game ID, module hashes, ABI, host architecture, translator version and project revision before loading a native module.
   - Covered functions execute natively on the emulation CPU thread.
   - Unsupported instructions, unsafe memory operations, VFPU gaps, exceptions, HLE boundaries, self-modifying code and unrecognized dynamic code remain on the ordinary PPSSPP JIT/interpreter path.
   - Preserve dispatcher boundaries, guest register state, delay slots, downcount/timing, breakpoints, watchpoints, interrupts and save-state behavior.
   - A failed validation or native entry must safely fall back to PPSSPP; never run a stale or partially validated artifact.

## Current semantic export artifact

The developer export writes `game-analysis.json` beside the existing `project.json` build manifest. It records the loaded function inventory, guest addresses, per-function source hashes, raw Allegrex instruction-word previews, and native AOT/fallback coverage. The current analyzer does not yet parse complete ELF/PRX module metadata, data sections, imports/exports, call graphs, or variable data flow; these are explicitly marked `not_analyzed`. Unknown names and variable meanings are never fabricated. The instruction preview is bounded, with the full instruction count and a completeness flag recorded for each function.

## JSON project contract (illustrative schema, not discovered game facts)

```json
{
  "format": "ppsspp-aot-project",
  "schema_version": 1,
  "game": {
    "game_id": "ULUS10466",
    "title": null,
    "region": "unknown",
    "source_hash": "sha256:...",
    "ppsspp_revision": "...",
    "translator_version": "..."
  },
  "modules": [
    {
      "module_id": "main",
      "name": "EBOOT",
      "format": "ELF",
      "load_base": "0x08800000",
      "code_ranges": [],
      "data_ranges": [],
      "imports": [],
      "exports": [],
      "functions": []
    }
  ],
  "functions": [
    {
      "id": "main:0x08804000",
      "address": "0x08804000",
      "size": 16,
      "source_hash": "sha256:...",
      "symbol": null,
      "display_name": "sub_08804000",
      "classification": {
        "domain": "unknown",
        "status": "unidentified",
        "confidence": 0.0,
        "evidence": []
      },
      "register_effects": [],
      "memory_effects": [],
      "calls": [],
      "instructions": [],
      "typed_ir": "ir/main/08804000.json",
      "generated_source": "generated/main/08804000.cpp",
      "editable_source": "src/main/08804000.cpp",
      "translation": {
        "status": "not_attempted",
        "host_targets": [],
        "fallback_reason": null
      }
    }
  ],
  "data_objects": [
    {
      "id": "main:data:0x09F00000",
      "address": "0x09F00000",
      "size": 4,
      "type": "unknown",
      "display_name": null,
      "semantic_tag": null,
      "status": "unidentified",
      "confidence": 0.0,
      "evidence": []
    }
  ],
  "user_annotations": [],
  "build": {
    "status": "not_built",
    "host_architecture": null,
    "native_module": null
  }
}
```

The example is only a format illustration. Its addresses, names and values are not claims about a real game's internals.

## Understanding variables and game systems

A machine address is not automatically a variable. The analyzer must distinguish:
- **Static data objects:** bytes in ELF/PRX data, BSS, constants and relocation-backed pointers.
- **Runtime state:** values reached through load/store instructions, pointers and structures. These require data-flow analysis and, when necessary, runtime traces.
- **Semantic variables:** concepts such as health, character, inventory, vehicle or physics state. These are hypotheses until supported by evidence such as read/write sites, call relationships, UI use, known symbols or user confirmation.

Represent types as unknown until proven. A variable record should include address/base expression, width, signedness, access sites, owning module, source hash, candidate semantic tag, evidence and confidence. Preserve the raw facts even when a user renames a field.

## Editing workflow

1. Load a game and choose **Analyze / Create native project**.
2. PPSSPP discovers executable modules and exports `project.json`, typed IR and source files.
3. The user searches functions/data by address, symbol, module or confirmed semantic label.
4. The user edits native source or explicit project annotations/patches. Changes are diffable and reversible.
5. Validate the changed functions, regenerate only affected translations, compile for the selected host ABI and package the result.
6. PPSSPP imports the package, verifies hashes/ABI and runs native-covered functions with normal JIT fallback.

## Incremental implementation stages

### Stage A — Project foundation
- Add a JSON schema/version and deterministic serializer.
- Export current function inventory, addresses, sizes, hashes, names, VFPU/leaf flags and translation status.
- Add strict parser/validator tests, round-trip tests and stable IDs.
- Do not label game semantics that are not yet identified.

### Stage B — PSPRecomp analysis bridge
- Build a small adapter/prototype that compares PSPRecomp's ELF/PRX and function analysis with PPSSPP's loaded-module/function inventory.
- Document unsupported formats, relocations, imports, overlays and decoder differences.
- Select exact reusable components only after source/license and C++ standard compatibility review.

### Stage C — Typed IR and editable functions
- Persist decoded Allegrex operations, control flow, delay slots, register effects, memory effects and call edges.
- Export per-function generated baseline and user-editable source.
- Add stale-source detection and incremental re-analysis.

### Stage D — Variables and semantic discovery
- Add data-section and relocation inventory.
- Add static data-flow, cross-reference and read/write-site analysis.
- Add optional runtime traces/watchpoints as evidence, not as unconditional gameplay overhead.
- Support candidate labels and user-confirmed names with provenance/confidence.

### Stage E — Native build and PPSSPP runtime
- Extend supported Allegrex/FPU/VFPU coverage conservatively.
- Connect the generated source to the existing native-module ABI.
- Keep memory/HLE/GE and all unsupported behavior in PPSSPP.
- Validate differential execution against the interpreter/JIT before enabling any new instruction family.

### Stage F — Game improvements and mod profiles
- Support game-specific, opt-in profiles for code changes, timing, multiplayer hooks, rendering changes and asset overrides.
- Keep code patches distinct from data/asset mods.
- Each feature declares supported game versions, dependencies, hashes, reversibility and tests.
- Do not promise universal 60/120 FPS, multiplayer or visual improvements; these require game-specific implementation and validation.

## Acceptance criteria

- A real ELF/PRX produces a valid, deterministic project JSON with no invented semantic labels.
- Editing one function changes only its corresponding generated output and invalidates dependent translations.
- Rebuilt ARM64 and desktop modules are rejected on the wrong host ABI or wrong game hash.
- Unsupported instructions continue through the PPSSPP fallback without changing game behavior.
- Differential tests compare registers, memory, PC, delay slots and timing against the interpreter/JIT.
- Tests cover malformed JSON, stale hashes, corrupt packages, dynamic PRX loading, self-modifying code, breakpoints, watchpoints, interrupts, save states and game restarts.
- No feature is described as complete until unit tests, host builds and real-game runtime validation pass.


## PSPRecomp reference selection

Several repositories use similar PSP recompilation names and their APIs/runtimes are not interchangeable. This plan selects `sp00nznet/psprecomp` as the reference static Allegrex/MIPS analyzer and C emitter. The PPSSPP integration keeps PPSSPP as the owner of the PSP runtime, including kernel/HLE, memory, scheduling, timing, audio, input and the GE/GPU pipeline. No source is copied solely because a repository has a similar name: evaluate file-level licensing and compatibility before reusing a component. The separate C++20 `jessicanataliagta/PSPRecomp` project is not the selected backend.
