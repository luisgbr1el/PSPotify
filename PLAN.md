# Plano de Implementação: PSPotify (Cliente Spotify 100% Nativo para PSP)

Este plano define a arquitetura e as etapas de desenvolvimento para um cliente de Spotify **100% nativo para PlayStation Portable (PSP)** — rodando diretamente no console, **sem PC ou servidor intermediário** — com conexão moderna à internet (Wi-Fi WPA2 + HTTPS/TLS 1.2+), interface em **`PSPGu` + `intraFont`**, e motor de áudio baseado no port do **`cspot`** (`feelfreelinux/cspot`).

---

## 1. Arquitetura Técnica (100% Nativa no PSP)

### 1.1 Conectividade Moderna (padrão PSPStore / YMPSP)
* **Wi-Fi (WPA2):** Uso do `wpa2psp` (integrado nativamente no CFW **ARK-4** ou como plugin PRX no PRO) para autenticar em redes 2.4 GHz WPA2.
* **Stack de Rede & TLS:** `PSPSDK` (`pspnet`, `pspnet_inet`, `pspnet_apctl`, `pspnet_resolver`) + **`mbedTLS`** (TLS 1.2+) + **`libcurl`** + **`cJSON`**.
* **Lições do YMPSP (`amdray/ympsp`):**
  1. **Sincronia NTP:** Atualizar o relógio/offset de tempo via UDP (`pool.ntp.org:123`) antes do handshake TLS para evitar rejeição de certificados.
  2. **Entropia de Hardware:** Alimentar o `mbedTLS` com entropia do gerador **KIRK PRNG** do PSP.

### 1.2 Motor de Áudio Nativo (`cspot` + `libvorbisidec` + `sceAudio`)
Como a Spotify Web API pública não entrega áudio bruto e o **Spotify Soloist** só possui binários para x86_64/ARM (desktop/Raspberry Pi), a reprodução 100% nativa no PSP será feita portando o **`cspot`** (`feelfreelinux/cspot`):
* **O que é o `cspot`:** Cliente Spotify Connect/streaming open-source escrito em **C++ moderno**, projetado para sistemas embarcados com pouca RAM (ESP32), usando **`mbedTLS`** e **`nanopb`** (Protocol Buffers).
* **Decodificação de Áudio:** O `cspot` baixa os chunks Ogg Vorbis criptografados (AES-128-CTR via `mbedTLS`), descriptografa em memória e entrega o fluxo Ogg Vorbis para decodificação via **`libvorbisidec` (Tremor — ponto fixo, já disponível em `pspdev`)**, enviando PCM 44.1 kHz estéreo direto para **`sceAudioOutputBlocking`**.
* **Compatibilidade de Bibliotecas no `pspdev`:** `libcurl.a`, `libmbedtls.a`, `libmbedcrypto.a`, `libmbedx509.a`, `libcjson.a`, `libvorbisidec.a`, `libogg.a` e `libintrafont.a` já estão disponíveis no toolchain.

---

## 2. Stack Tecnológica

* **SDK & Linguagem:** `pspdev` / `pspsdk` (C11 + C++17 para o núcleo do `cspot`).
* **Interface Gráfica (480×272):** **`PSPGu` + `intraFont`** (uso mínimo de RAM, compatível com PSP-1000 de 32 MB).
* **Rede & API:** `libcurl` + `mbedTLS` + `cJSON` (Spotify Web API para busca, playlists, biblioteca e capas).
* **Streaming & Crypto Spotify:** `cspot` + `nanopb` + `mbedTLS` (Shannon / Mercury / spclient).
* **Áudio:** `libvorbisidec` (Tremor) + `libogg` + `sceAudio`.
* **Login OAuth2:** `qrcodegen` (C) para exibir QR Code na tela do PSP.

---

## 3. Fases de Implementação

### Fase 0: Setup do Toolchain & PoC de Rede Moderna (Atual)
**Objetivo:** Compilar e rodar o `EBOOT.PBP` base com `PSPGu` + `intraFont` conectando ao Wi-Fi WPA2, sincronizando NTP e batendo em `https://api.spotify.com/v1/me`.
1. Garantir dependências do WSL Ubuntu para o `pspdev` (`make`, `libmpc3`, `libarchive13`).
2. Compilar o projeto base (`Makefile`, `src/main.c`, `src/net.c`, `src/ui.c`).
3. Testar no **PPSSPP** e/ou **PSP real (ARK-4)** validando Wi-Fi + NTP + resposta HTTP `401` da API do Spotify (handshake TLS 1.2+ funcionando).

### Fase 1: Fundação de UI (`PSPGu` + `intraFont`) e Gerenciamento de Memória
**Objetivo:** Estruturar a interface 480×272 e persistência no Memory Stick (`ms0:/PSP/GAME/PSPotify/`).
1. Implementar sistema de telas e navegação via `sceCtrl` (D-Pad, X/O/Triângulo/Quadrado, L/R):
   * **Conexão / Splash**
   * **Login (QR Code OAuth2)**
   * **Home / Playlists**
   * **Busca** (usando `sceUtilityOskInitStart` — teclado virtual nativo do PSP)
   * **Now Playing** (capa do álbum em textura GU, título, artista, progresso, Play/Pause/Seek/Volume)
2. Implementar carregamento assíncrono e cache de capas (decodificação JPEG/PNG com `libjpeg`/`stb_image` redimensionada para textura GU `128×128` ou `256×256` em VRAM/RAM, mantendo no máximo 3–4 capas em memória).

### Fase 2: Autenticação OAuth2 PKCE e Spotify Web API
**Objetivo:** Autenticar a conta do usuário no PSP e navegar pelo catálogo.
1. Criar App no **Spotify for Developers Dashboard** (escopos de leitura de biblioteca, playlists, busca e `streaming` / playback).
2. Implementar **OAuth2 PKCE** no PSP:
   * Gerar `code_verifier` e `code_challenge` (SHA-256 via `mbedTLS`).
   * Subir micro-servidor HTTP temporário no PSP (porta `8888`) e exibir **QR Code** na tela para o usuário aprovar o login no celular na mesma rede Wi-Fi e redirecionar o `code` direto para o PSP.
   * Salvar `access_token` e `refresh_token` em `ms0:/PSP/GAME/PSPotify/auth.json` com renovação automática.
3. Implementar cliente REST (`spotify_api.c`) em thread separada para Playlists, Faixas, Busca e Capas.

### Fase 3: Port do `cspot` para PSPSDK (Camada de Rede, Cripto e Protobuf)
**Objetivo:** Adaptar o núcleo C++ do `feelfreelinux/cspot` para compilar no `psp-g++` e rodar sobre `sceNetInet` + `mbedTLS`.
1. Adicionar `cspot` e `nanopb` em `third_party/` (ou `deps/`), atualizando o `Makefile` para compilar C++17 (`-std=gnu++17 -fno-exceptions -fno-rtti` ou com exceções se o `cspot` exigir, testando impacto no tamanho do binário).
2. Implementar a camada de abstração de plataforma (**Bell** / sockets / threads / mutexes / tempo) do `cspot` mapeando para:
   * **Sockets & TLS:** `sceNetInet` POSIX sockets + `mbedTLS` (já presente no `pspdev`).
   * **Threads & Sincronização:** `pspkernel` (`sceKernelCreateThread`, `SceKernelSema` / `pthread` via `libpthread.a` do `pspdev`).
   * **Persistência:** Credenciais/blob de autenticação salvos em `ms0:/PSP/GAME/PSPotify/cspot_auth.json`.
3. Validar conexão ao Access Point (AP) do Spotify, autenticação via token OAuth2 e recebimento de comando Spotify Connect (o PSP aparece como dispositivo *"PSPotify"* no app oficial do celular/PC ou aceita URI de faixa diretamente da UI).

### Fase 4: Pipeline de Áudio Nativo (`cspot` -> `libvorbisidec` -> `sceAudio`)
**Objetivo:** Decodificar Ogg Vorbis descriptografado e tocar sem engasgos no hardware do PSP.
1. Integrar o fluxo de chunks AES-128-CTR do `cspot` com um **Ring Buffer** em RAM (~512 KB, alinhado para leitura contínua).
2. Conectar o decodificador **`libvorbisidec` (`ivorbisfile.h`)** usando callbacks customizados (`ov_open_callbacks`) lendo do Ring Buffer.
3. Criar thread de áudio de alta prioridade (`sceAudioChReserve` + `sceAudioOutputBlocking`) consumindo PCM 16-bit / 44.1 kHz estéreo.
4. Otimizar pre-buffering para o Wi-Fi 802.11b do PSP (iniciar playback após acumular ~128 KB) e suportar controles de Play/Pause, Seek, Next/Prev e Volume.

### Fase 5: Estabilidade, Energia e Empacotamento (PSPStore)
**Objetivo:** Garantir estabilidade em hardware real (incluindo PSP-1000 de 32 MB) e preparar release.
1. Tratar suspensão (`PSP_POWER_CB_SUSPEND` / `RESUME`): pausar thread de áudio, encerrar sockets e reconectar ao acordar o PSP.
2. Ajustar limites de heap (`PSP_HEAP_SIZE_KB`) e evitar vazamentos/fragmentação durante trocas de música.
3. Gerar `ICON0.PNG`, `PIC1.PNG` e `EBOOT.PBP` final pronto para distribuição na **PSPStore**.

---

## 4. Riscos Técnicos e Mitigações

| Risco | Impacto | Mitigação |
| :--- | :--- | :--- |
| **PlayPlay DRM / `audio_key error 0 1`** | Contas mais novas ou faixas lossless podem ter pedido de chave rejeitado pelo servidor do Spotify no protocolo legado | Testar cedo na Fase 3 com a conta real; priorizar perfis/qualidade Ogg Vorbis padrão (96/160/320 kbps) e exibir erro claro na UI se o servidor exigir PlayPlay DRM. |
| **PSP-1000 com apenas 32 MB de RAM** | OOM ao combinar `PSPGu`, `libcurl`, `mbedTLS`, `cspot` e buffers | Usar `PSPGu` + `intraFont` (muito leve), `libvorbisidec` (ponto fixo, baixo consumo) e limitar cache de capas em RAM. |
| **Exceções/STL do C++ no `cspot`** | Aumento do `EBOOT.PBP` ou conflitos de threads | Usar `libpthread` do `pspdev` para `std::thread`/`std::mutex` do `cspot` e medir consumo de RAM desde o início da Fase 3. |
