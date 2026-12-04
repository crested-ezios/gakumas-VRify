# Third-party notices

gakumas-VRify builds on Localify and includes adapted integration code under [GPL-3.0](LICENSE). Preserve upstream copyright and license notices in source and binary distributions.

| Component | Source and notices |
| --- | --- |
| GakuLoader consumer SDK | Unmodified public C ABI and optional paths-service headers in [sdk/gakuloader](sdk/gakuloader/PROVENANCE.md); complete [MIT notice](sdk/gakuloader/LICENSE), copyright 2026 GakuLoader Contributors. No Loader implementation is included. |
| Localify | Pinned by `upstream.lock.json`; fetched license: `.upstream/localify/LICENSE` |
| Gakumas VR | Adapted VR pose composition (roll isolation), World Grip spatial drag, Live/non-Live spatial scale/IPD profiles, and non-Live 3D/video degradation & fallback fuse logic from [deadpixel134/gakumas-vr](https://github.com/deadpixel134/gakumas-vr) (`@TBluebox12` and contributors, commit `542cf957d52a8f1c0c7d096ee0636229399d9e9d`), licensed under `GPL-3.0-only` ([GPL-3.0](LICENSE)). |
| OpenXR header subset | [Provenance](deps/openxr/README.md), [Apache-2.0](deps/openxr/LICENSE-APACHE-2.0.txt) or [MIT](deps/openxr/LICENSE-MIT.txt) |
| OpenXR loader | Official Khronos 1.1.61 binary fetched by `package-vr.ps1`; its supplied license is available in `.tools/openxr-loader-1.1.61/share/doc/openxr/LICENSE` after packaging |
| SMAA | [License and copyright notices](src/vr/d3d11/smaa/LICENSE.txt) |
| CMAA2 | [License and copyright notices](src/vr/d3d11/cmaa2/LICENSE.txt) |
| Dear ImGui | Fetched upstream `src/imgui/LICENSE.txt` |
| MinHook | Fetched upstream `deps/minhook/LICENSE.txt` |
| RapidJSON | Fetched upstream `deps/rapidjson/license.txt`, including its component notices |
| UnityResolve | Fetched upstream `src/deps/UnityResolve/LICENSE` |
| Conan dependencies | Versions/revisions pinned in `conan-release.lock`; package notices are in `.tools/conan2/p/*/p/licenses/` after dependency installation |
| Quest controller illustrations | [Supplied Oculus usage terms](docs/controller-guide/source/Oculus%20lineart%20attribution.txt); the exported guides refer to the corresponding controllers |

Third-party materials retain their own terms. The project's GPL license does not replace the controller illustration terms or other separately licensed components. No game assets are distributed here.
