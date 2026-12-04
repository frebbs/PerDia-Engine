# Licences of the tools that made the assets

The licence texts below are pinned copies (retrieved **2026-11-26** from the sources named at the top of each file)
of the licences of the model files that made the art and music of earlier games built on the engine. None of those
assets is in this repository (the engine ships no art or music: [../LICENSE](../LICENSE)); the folders named below are
the games' own, and what each model made, with prompts and seeds, is in each game's `assets/SOURCES.md`.

| Assets | Model / tool | Licence | File |
|---|---|---|---|
| Sprites, backgrounds, grove depth layers (`sprites/`, `backgrounds/`, `groves/`) | Z-Image-Turbo (Tongyi-MAI), weights from the ComfyUI repackage `Comfy-Org/Z-Image-Turbo` (tagged apache-2.0), downloaded 2026-11-17 | Apache 2.0 | [z-image-turbo_LICENSE.txt](z-image-turbo_LICENSE.txt) |
| The Coil head (`sprites/coil_head.png`), edited from the Coil segment | Qwen-Image-Edit-2509 (Qwen team, Alibaba), weights `qwen_image_edit_2509_fp8mixed` from `Comfy-Org/Qwen-Image-Edit_ComfyUI` (tagged apache-2.0), verified 2026-11-27 | Apache 2.0 | [qwen-image-edit-2509_LICENSE.txt](qwen-image-edit-2509_LICENSE.txt) |
| Music loops (`music/*.ogg`) | ACE-Step 1.5 turbo, weights from `Comfy-Org/ACE-Step-1.5` (tagged apache-2.0), downloaded 2026-11-22 | MIT (upstream `ace-step/ACE-Step-1.5`, since 2026-01-16) | [ace-step-1.5_LICENSE.txt](ace-step-1.5_LICENSE.txt) |
| Cut-outs of the grove depth layers (`groves/*_tree_*.png`) | BiRefNet (Peng Zheng et al., github.com/ZhengPeng7/BiRefNet), local `birefnet.safetensors` run through ComfyUI's loader on the CPU, verified 2026-11-28 | MIT | [birefnet_LICENSE.txt](birefnet_LICENSE.txt) |
| 4K upscaling of the backdrops and the grove depth layers (`groves/`) | 4xNomosWebPhoto_RealPLKSR by Philip Hofmann (github.com/Phhofm/models), RealPLKSR architecture | CC BY 4.0 (attribution in THIRD-PARTY-NOTICES.md) | [4xNomosWebPhoto_RealPLKSR.txt](4xNomosWebPhoto_RealPLKSR.txt) |
| Video loops baked into frame atlases (`video/*.png`), animated from the backdrops and the guardian sprites | Wan 2.2 TI2V-5B (Wan-AI, Alibaba), weights `wan2.2_ti2v_5B_fp16` from `Comfy-Org/Wan_2.2_ComfyUI_Repackaged` (tagged apache-2.0), downloaded 2026-11-22, verified 2026-11-28 | Apache 2.0 | [wan-2.2_LICENSE.txt](wan-2.2_LICENSE.txt) |

Sound effects are synthesised in code (`src/audio/sfx.c`); no third-party audio ships. Wan 2.2 made its first
assets on 2026-11-28 (the video loops; MiniMax H3 is never used: LEGAL.md 5.1). BiRefNet made its first shipped asset on 2026-11-28
(the grove trees). Everything made with these tools was viewed or listened to in the game and approved by the author before it was kept.
