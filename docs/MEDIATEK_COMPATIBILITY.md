# MediaTek / Mali Compatibility Guide (Zalith Launcher 2 Fork)

## Target Device

- **Device:** Infinix GT 30 Pro
- **SoC:** MediaTek Dimensity 8350 Ultimate
- **GPU:** ARM Mali-G615 MC6 (Valhall)
- **OS:** ARM64 Android 16

## Recommended Settings (MC 26.3 / 26.30+)

1. **Graphics Backend Selection:** `Auto (Recommended)`
2. **MediaTek / Mali Optimization Profile:** `Auto` (automatically applies `Balanced` on Mali GPUs; `Performance` increases shader cache to 128 MiB and enables FSR1 Quality)
3. **Renderer:** Leave as `MobileGlues` (or install an independent `MobileGL` V2 plugin; the backend manager evaluates both separately)
4. **Custom Vulkan Driver:** Optional. On MC 26.2–26.3, stock Mali-G615 drivers lack `VK_KHR_push_descriptor`, so Auto mode selects **MobileGlues (OpenGL -> ANGLE-on-Vulkan)**. If you install a GPU-matched Mali **PanVK** plugin that passes every Vulkan capability check, Auto mode can select it automatically.

## Device & Version Compatibility Matrix

| Minecraft Version | Stock Mali-G615 Vulkan | PanVK (Full VK 1.3) | MobileGlues (ANGLE) | MobileGL Plugin | Krypton / GL4ES / Zink |
|---|---|---|---|---|---|
| `<= 1.16.5` | N/A | N/A | Supported (SFPEW ON) | Plugin-dependent | Supported |
| `1.17 – 1.21.x / 26.1` | N/A | N/A | Supported (SFPEW bypassed) | Plugin-dependent | Supported (legacy) |
| `26.2 – 26.3.x` | Incompatible (missing `VK_KHR_push_descriptor`) | Supported if all checks pass | **Recommended** (SFPEW bypassed + ANGLE) | Supported if installed | Incompatible / caveats |
| `26.4+` | Supported when core features pass | Supported if all checks pass | Supported fallback | Supported if installed | Incompatible |

## Mod Notes

- **Fabric API / Sodium (0.9.x+):** Works best with MobileGlues ANGLE-on-Vulkan on Mali GPUs.
- **Iris Shaders:** Requires OpenGL (`preferredGraphicsBackend:"opengl"`) on MC 26.2–26.3; Auto mode selects OpenGL automatically when Iris is detected.

## Building & Installing via GitHub Actions

1. Push your fork changes (after explicit approval) to GitHub.
2. Open the **Actions** tab → **Build CI** (or **Build APK** workflow).
3. Download the `debug apk (arm64)` artifact and extract the APK.
4. Install on your Infinix GT 30 Pro (`arm64-v8a`).

## On-Device Visual Validation Checklist (Phase 6)

Because physical MediaTek hardware is not attached to the build VM, run this checklist on your Infinix GT 30 Pro and collect a **Graphics Compatibility Diagnostics** report (Settings → Renderer → Graphics Compatibility Diagnostics → Copy Report):

- [ ] Launch screen / Mojang logo renders cleanly (no black screen)
- [ ] Main menu background panorama renders properly
- [ ] Minecraft logo, buttons, and GUI text render without corruption
- [ ] Create / load world completes without crash or freeze
- [ ] Terrain chunks render (no invisible / X-ray / black blocks)
- [ ] Block textures and mipmaps look correct
- [ ] Entities (player, mobs, items) render properly
- [ ] Sky, sun, moon, clouds, and stars render
- [ ] Lighting, smooth lighting, and shadows match desktop Java
- [ ] Transparency (water, glass, leaves, ice) sorts correctly
- [ ] Inventory, hotbar, tooltips, and chat GUI render cleanly
- [ ] Particles (rain, smoke, torches, breaking blocks) render
- [ ] Post-processing effects (blur, vignette, nausea, underwater tint) render
- [ ] Verify older MC version (e.g., `1.20.4` / `1.21.4` / `26.1`) still launches cleanly
- [ ] Verify `26.3` Vanilla, Fabric, Sodium, and Iris (if installed)
