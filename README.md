<p align="center">
  <img src="assets/banner.jpg" alt="Hellraiser: Revival - Traversal Stutter Fix" width="100%">
</p>

<p align="center">
  <a href="https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/tree/main/download"><img src="https://img.shields.io/badge/download-v1.72-c8261e?style=for-the-badge" alt="Download"></a>
  <img src="https://img.shields.io/badge/Unreal%20Engine-5.6-222?style=for-the-badge" alt="UE 5.6">
  <img src="https://img.shields.io/badge/Windows%20%7C%20Linux%20%7C%20Steam%20Deck-eebe5f?style=for-the-badge&labelColor=222" alt="Platforms">
</p>

<h3 align="center">⚡ Recommended: use it with <b>SCSKiller</b> to compile the shaders<br>⚡ Recomendado: use junto com o <b>SCSKiller</b> para compilar as shaders</h3>

<p align="center">
  <b><a href="#english">English</a></b> &nbsp;•&nbsp; <b><a href="#português">Português (Brasil)</a></b>
</p>

---

# English

**A single DLL (`dsound.dll`) for _Clive Barker's Hellraiser: Revival_ (Steam, Unreal Engine 5.6) that removes the hitches when you walk through the map, enter rooms and go through loading doors.** It also improves texture streaming, raises LOD, reduces pop-in and lowers frame time.

Works on any PC: every setting marked `auto` adapts to your video memory, CPU, RAM and GPU brand (NVIDIA, AMD, Intel). No UE4SS needed, and it works together with **Ultra+** and **SCSKiller**.

> [!IMPORTANT]
> **Use it with SCSKiller to compile the shaders.** This mod fixes traversal (rooms, doors, streaming, LOD) and leaves shader/PSO compilation to **SCSKiller** (`d3d12.dll`), so the two together remove both kinds of stutter.
> In the SCSKiller app turn on **"Record while I play"** and **"Traversal stutter fix"**, play normally, and after a session click **"Compile"**. The shaders you hit are then compiled ahead of time and stop stuttering the next time. Repeat now and then as you reach new areas.

## What it improves

| Problem in the original game | What the mod does |
|---|---|
| 16-30 ms hitch every time you enter a room with many lights | All lights use Virtual Shadow Maps (VSM), so rooms no longer create classic shadow maps on the spot **(new in 1.72)** |
| Map-change doors freeze for **~5.3 s** | Doors now take **~1.7 s**: the loading screen closes as soon as the map is loaded, no extra shader precompile during the change |
| ~75 ms hitch about 2 minutes into every session | Unreal's PSO cache no longer deletes hundreds of pipelines in the video driver every 60 s |
| 20-30 ms hitches from the sky | Real-time sky light captured one cube face per frame |
| Freeze when you quickly go back into a room | **StreamGuard**: if Unreal loses a room, a short memory collection runs so the game doesn't hang |
| Areas loading all at once | Areas load in small slices with an **adaptive budget** that follows your real frame time (raised during loading screens so they finish sooner) |
| Blurry textures when turning the camera | Texture pool sized from your VRAM, uploads spread over frames |
| Pop-in | Longer draw/LOD distances for objects, foliage and characters (by VRAM), HLOD warmed up before it appears |
| Game saves its PSO cache every 30 s mid-game | PSO logging and mid-game saves turned off |
| First pass through a door reads ~1.3 GB from disk | **Prewarm**: learns what each door reads and keeps it in Windows' RAM cache on the next starts (ships with the early-game doors already learned) |

Also included:

- Native engine fixes: render target pool, upload heap and distance field buffers kept instead of being rebuilt
- Every non-graphics setting from Ultra+ (streaming, IO, garbage collection, D3D12), with **graphics left at the game's defaults**
- Unreal's async loading thread on from the first start
- Large memory frees on a background thread, higher priority for the game/render/RHI threads, 0.5 ms timer
- No motion blur, no chromatic aberration, no film grain, 16x anisotropic filtering (easy to undo in the ini)
- NVIDIA Aftermath crash tracking turned off (it is only for crash debugging)
- **Crash guard**: if the game closes on its own in the first 90 s two starts in a row, the mod switches itself to safe mode
- Log with average ms, 1% low, p99 and every hitch (`HellraiserStutterFix.log`)
- No FPS limiter of its own (optional in the ini, `[FpsLimit]`); NVIDIA Reflex stays in the game menu

**Result on the test PC** (RTX 5090, 4K, DLSS Frame Generation): room entries without hitches, map-change doors in ~1.7 s, no shader stutter, 1% low between 10 and 12 ms.

## Download

- ⬇️ **[Windows (zip)](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/raw/main/download/Hellraiser-Revival-Traversal-Stutter-Fix-1.72-Windows.zip)**
- ⬇️ **[Linux / Steam Deck (zip)](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/raw/main/download/Hellraiser-Revival-Traversal-Stutter-Fix-1.72-Linux-SteamDeck.zip)** (same DLL, tutorial with the Proton launch option)

All versions are in the [`download/`](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/tree/main/download) folder.

## Install on Windows

1. Download and extract the Windows zip.
2. Steam → right-click the game → **Manage** → **Browse local files**.
3. Copy the **`Hellraiser`** folder from the zip into the game folder and merge.
   `dsound.dll` and `HellraiserStutterFix.ini` must end up in `Hellraiser\Binaries\Win64`, next to `Hellraiser-Win64-Shipping.exe`.
4. Start the game. Everything applies from the first start.
5. Optional check: `HellraiserStutterFix.log` (same folder) shows `init: engine tick hooked` and `engine: N of N settings applied`.

## Install on Linux / Steam Deck

1. Copy the **`Hellraiser`** folder into the game folder, as on Windows.
2. Steam → right-click the game → **Properties** → **Launch options**:
   ```
   WINEDLLOVERRIDES="dsound=n,b" %command%
   ```
   With Ultra+ (UE4SS) too:
   ```
   WINEDLLOVERRIDES="dsound,dwmapi=n,b" %command%
   ```
3. Start the game. Proton 9 or newer (or GE-Proton) recommended. With less than 3 GB of VRAM (e.g. Steam Deck) the `auto` values keep the game's own values.

## Recommended: SCSKiller for shaders (+ Ultra+ optional)

The three mods are made to work together, each with its own job and its own file in `Win64`:

| Mod | File | Job |
|---|---|---|
| **This mod** | `dsound.dll` | Engine, doors, loading screens, area and texture streaming, LOD/pop-in, prewarm, crash guard |
| **Ultra+** (UE4SS) | `dwmapi.dll` | Image quality and lighting (Lumen, shadows, fog, reflections) and its native fixes |
| **SCSKiller** | `d3d12.dll` | Shader/PSO compilation and GPU memory |

- This mod detects Ultra+ by itself and leaves to it what it controls (Reflex, VSync, fog...). The log shows `ultra+: found`.
- No tug of war: if another mod changes one of this mod's settings, this mod leaves it alone. Only your image choices (no motion blur / grain / chromatic aberration, 16x aniso) are put back.
- With SCSKiller in the folder, D3D12 memory is left to it.
- **Tips:** in the SCSKiller app keep **"Record while I play"** and **"Traversal stutter fix"** on and click **"Compile"** after playing now and then. In Ultra+'s `UltraPlusConfig.ini` (`ue4ss\Mods\UltraPlusExtensions\scripts\config`) use `MotionBlur=0`, `FilmGrain=off`, `ChromaticAberration=off`.
- Install order doesn't matter, and using only one or two of the three works too.

## Settings

Everything is in `HellraiserStutterFix.ini` (comments in Portuguese). `1` = on, `0` = off, a line starting with `;` is off. To force a value, replace `auto` with a number.

- Want motion blur, grain or chromatic aberration back? Put `;` at the start of that line.
- Weaker GPU and the higher LOD costs too much? Put `;` on the `r.ViewDistanceScale`, `r.StaticMeshLODDistanceScale`, `foliage.LODDistanceScale` and `r.SkeletalMeshLODBias` lines.
- Something wrong after a door (no floor, black screen, cut sound)? Set `[Door] Mode=1` or `Mode=0`.

## Uninstall

1. Delete from `Hellraiser\Binaries\Win64`: `dsound.dll` and every `HellraiserStutterFix.*` file (`.ini`, `.log`, `.prev.log`, `.state`, `.warm`, `.guard`).
2. In `%LOCALAPPDATA%\Hellraiser\Saved\Config\Windows\Engine.ini` delete the block from `; HellraiserStutterFix begin` to `; HellraiserStutterFix end` (a backup is kept as `Engine.ini.hrfix.bak`).
3. On Linux, also remove the launch option.

## Compatibility and problems

- Steam version, Unreal Engine 5.6. Works with ReShade, UE4SS, Ultra+ and SCSKiller.
- If another mod already uses `dsound.dll`, only one of the two can be installed.
- Having a problem? Run `HellraiserStutterFix-CollectReport.bat` (in [`src/`](src)) – it puts a zip with the logs on your Desktop (your Windows user name is removed). Open an [issue](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/issues) and attach it, with your specs and the other mods you use.

## For developers

The full source is in [`src/`](src) (`main.cpp`, single file, C++17). Build notes and engine addresses are in [`src/BUILD.txt`](src/BUILD.txt). To build with mingw-w64:

```
python3 src/make_default_ini.py mod/Hellraiser/Binaries/Win64/HellraiserStutterFix.ini src/default_ini.h
x86_64-w64-mingw32-g++ -O2 -std=c++17 -shared -o dsound.dll src/main.cpp src/dsound.def -static -static-libgcc -static-libstdc++ -s -luuid
```

Engine settings are applied in the game's memory through the console manager (vtable hook on `UGameEngine::Tick`, no code patching), so UE4SS signature scans keep working.

---

# Português

**Uma única DLL (`dsound.dll`) para _Clive Barker's Hellraiser: Revival_ (Steam, Unreal Engine 5.6) que tira os engasgos ao andar pelo mapa, entrar nas salas e passar pelas portas de carregamento.** Também melhora o streaming de texturas, aumenta o LOD, reduz o pop-in e baixa o ms por quadro.

Funciona em qualquer PC: todo ajuste marcado como `auto` se adapta à memória de vídeo, processador, RAM e marca da placa (NVIDIA, AMD, Intel). Não precisa de UE4SS, e funciona junto com o **Ultra+** e o **SCSKiller**.

> [!IMPORTANT]
> **Use junto com o SCSKiller para compilar as shaders.** Este mod corrige a travessia (salas, portas, streaming, LOD) e deixa a compilação de shaders/PSOs com o **SCSKiller** (`d3d12.dll`), então os dois juntos tiram os dois tipos de engasgo.
> No app do SCSKiller ligue **"Gravar enquanto eu jogo"** e a **"Correção de engasgos de travessia"**, jogue normalmente e, depois da sessão, clique em **"Compilar"**. As shaders que apareceram ficam compiladas antes e não engasgam mais na próxima vez. Repita de vez em quando, conforme chegar em áreas novas.

## O que melhora

| Problema no jogo original | O que o mod faz |
|---|---|
| Engasgo de 16-30 ms toda vez que entra numa sala com muitas luzes | Todas as luzes usam sombras virtuais (VSM), então as salas não criam mais mapas de sombra na hora **(novo na 1.72)** |
| Portas que trocam de mapa travam por **~5,3 s** | Agora levam **~1,7 s**: a tela de carregamento sai assim que o mapa carrega, sem pré-compilação extra de shaders na troca |
| Engasgo de ~75 ms uns 2 minutos depois de abrir o jogo | O cache de PSOs da Unreal não apaga mais centenas de pipelines no driver de vídeo a cada 60 s |
| Engasgos de 20-30 ms vindos do céu | Luz do céu em tempo real capturada uma face por quadro |
| Travamento ao voltar rápido numa sala | **StreamGuard**: se a Unreal perder uma sala, faz uma coleta de memória curta para o jogo não travar |
| Áreas carregando de uma vez | Áreas carregam em fatias pequenas, com **orçamento adaptativo** que segue o tempo real do quadro (maior nas telas de carregamento, para terminarem antes) |
| Textura borrada ao virar a câmera | Pool de texturas pela sua VRAM, envio espalhado entre quadros |
| Pop-in | Distância de desenho/LOD maior para objetos, vegetação e personagens (pela VRAM), HLOD preparado antes de aparecer |
| O jogo salva o cache de PSO a cada 30 s no meio do jogo | Registro de PSO e salvamento no meio do jogo desligados |
| A primeira passagem por uma porta lê ~1,3 GB do disco | **Pré-aquecimento**: aprende o que cada porta lê e deixa na RAM do Windows nas próximas aberturas (já vem com as portas do começo aprendidas) |

Também inclui:

- Correções nativas de motor: pool de render targets, upload heap e buffers de distance field mantidos em vez de recriados
- Todos os ajustes não gráficos do Ultra+ (streaming, IO, coleta de memória, D3D12), com **os gráficos no padrão do jogo**
- Thread de carregamento assíncrono da Unreal ligada já no primeiro início
- Liberação de memória grande em segundo plano, prioridade maior para as threads do jogo/render/RHI, timer em 0,5 ms
- Sem motion blur, sem aberração cromática, sem granulado, anisotrópico 16x (fácil de desfazer no ini)
- Rastreamento de crash NVIDIA Aftermath desligado (serve só para depurar crashes)
- **Proteção contra crash**: se o jogo fechar sozinho nos primeiros 90 s duas vezes seguidas, o mod entra sozinho em modo seguro
- Log com média de ms, 1% low, p99 e cada engasgo (`HellraiserStutterFix.log`)
- Sem limitador de FPS próprio (opcional no ini, `[FpsLimit]`); o NVIDIA Reflex fica no menu do jogo

**Resultado no PC de teste** (RTX 5090, 4K, DLSS Frame Generation): entrada nas salas sem engasgo, portas de troca de mapa em ~1,7 s, sem engasgo de shader, 1% low entre 10 e 12 ms.

## Download

- ⬇️ **[Windows (zip)](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/raw/main/download/Hellraiser-Revival-Traversal-Stutter-Fix-1.72-Windows.zip)**
- ⬇️ **[Linux / Steam Deck (zip)](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/raw/main/download/Hellraiser-Revival-Traversal-Stutter-Fix-1.72-Linux-SteamDeck.zip)** (mesma DLL, tutorial com a opção do Proton)

Todas as versões ficam na pasta [`download/`](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/tree/main/download).

## Instalar no Windows

1. Baixe e extraia o zip do Windows.
2. Steam → botão direito no jogo → **Gerenciar** → **Ver arquivos locais**.
3. Copie a pasta **`Hellraiser`** do zip para a pasta do jogo e junte.
   O `dsound.dll` e o `HellraiserStutterFix.ini` devem ficar em `Hellraiser\Binaries\Win64`, ao lado do `Hellraiser-Win64-Shipping.exe`.
4. Abra o jogo. Tudo vale já no primeiro início.
5. Conferência opcional: o `HellraiserStutterFix.log` (mesma pasta) mostra `init: engine tick hooked` e `engine: N of N settings applied`.

## Instalar no Linux / Steam Deck

1. Copie a pasta **`Hellraiser`** para a pasta do jogo, igual ao Windows.
2. Steam → botão direito no jogo → **Propriedades** → **Opções de inicialização**:
   ```
   WINEDLLOVERRIDES="dsound=n,b" %command%
   ```
   Com o Ultra+ (UE4SS) junto:
   ```
   WINEDLLOVERRIDES="dsound,dwmapi=n,b" %command%
   ```
3. Abra o jogo. Recomendado Proton 9 ou mais novo (ou GE-Proton). Com menos de 3 GB de VRAM (ex.: Steam Deck) os valores `auto` mantêm os do jogo.

## Recomendado: SCSKiller para as shaders (+ Ultra+ opcional)

Os três mods foram feitos para trabalhar juntos, cada um com sua parte e seu próprio arquivo na `Win64`:

| Mod | Arquivo | Parte |
|---|---|---|
| **Este mod** | `dsound.dll` | Motor, portas, telas de carregamento, streaming de áreas e texturas, LOD/pop-in, pré-aquecimento, proteção contra crash |
| **Ultra+** (UE4SS) | `dwmapi.dll` | Qualidade de imagem e iluminação (Lumen, sombras, neblina, reflexos) e as correções nativas dele |
| **SCSKiller** | `d3d12.dll` | Compilação de shaders/PSOs e memória da placa de vídeo |

- Este mod detecta o Ultra+ sozinho e deixa com ele o que ele controla (Reflex, VSync, neblina...). O log mostra `ultra+: found`.
- Sem briga de valores: se outro mod mudar um ajuste deste mod, este mod deixa com ele. Só as suas escolhas de imagem (sem motion blur / granulado / aberração cromática, aniso 16x) voltam.
- Com o SCSKiller na pasta, a memória D3D12 fica com ele.
- **Dicas:** no app do SCSKiller deixe ligados **"Gravar enquanto eu jogo"** e a **"Correção de engasgos de travessia"**, e de vez em quando, depois de jogar, clique em **"Compilar"**. No `UltraPlusConfig.ini` do Ultra+ (`ue4ss\Mods\UltraPlusExtensions\scripts\config`) use `MotionBlur=0`, `FilmGrain=off`, `ChromaticAberration=off`.
- A ordem de instalação não importa, e usar só um ou dois dos três também funciona.

## Ajustes

Tudo fica no `HellraiserStutterFix.ini` (comentários em português). `1` = ligado, `0` = desligado, linha começando com `;` fica desligada. Para forçar um valor, troque `auto` por um número.

- Quer o motion blur, o granulado ou a aberração cromática de volta? Coloque `;` no início da linha.
- Placa mais fraca e o LOD maior pesa? Coloque `;` nas linhas `r.ViewDistanceScale`, `r.StaticMeshLODDistanceScale`, `foliage.LODDistanceScale` e `r.SkeletalMeshLODBias`.
- Algo estranho depois de uma porta (sem chão, tela preta, som cortado)? Use `[Door] Mode=1` ou `Mode=0`.

## Desinstalar

1. Apague de `Hellraiser\Binaries\Win64`: o `dsound.dll` e todos os arquivos `HellraiserStutterFix.*` (`.ini`, `.log`, `.prev.log`, `.state`, `.warm`, `.guard`).
2. Em `%LOCALAPPDATA%\Hellraiser\Saved\Config\Windows\Engine.ini` apague o bloco de `; HellraiserStutterFix begin` até `; HellraiserStutterFix end` (fica uma cópia em `Engine.ini.hrfix.bak`).
3. No Linux, tire também a opção de inicialização.

## Compatibilidade e problemas

- Versão Steam, Unreal Engine 5.6. Funciona com ReShade, UE4SS, Ultra+ e SCSKiller.
- Se outro mod já usa `dsound.dll`, só um dos dois pode ficar instalado.
- Deu problema? Rode o `HellraiserStutterFix-CollectReport.bat` (em [`src/`](src)): ele cria um zip com os logs na sua Área de Trabalho (o seu nome de usuário do Windows é removido). Abra uma [issue](https://github.com/Vevo999/Hellraiser-Revival-Traversal-Stutter-Fix/issues) com o zip, as specs do PC e os outros mods que você usa.

## Para desenvolvedores

O código completo está em [`src/`](src) (`main.cpp`, arquivo único, C++17). Notas de build e endereços do motor em [`src/BUILD.txt`](src/BUILD.txt). Comandos de build com mingw-w64 na seção em inglês acima.

---

<p align="center"><sub>Fan-made mod, not affiliated with the game's developers or the Hellraiser rights holders. / Mod feito por fã, sem ligação com os donos do jogo ou da marca Hellraiser.</sub></p>
