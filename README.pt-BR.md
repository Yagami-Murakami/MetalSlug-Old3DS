# Metal Slug Native — Old Nintendo 3DS

[English](README.md)

Port não oficial de Metal Slug (1996, Neo Geo MVS) baseado em recompilação estática, adaptado e otimizado para o **Nintendo 3DS original (Old 3DS)** (`ARM11 MPCore @ 268 MHz`, sem overclock), a partir de [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) e [NeoGeoRecomp](https://github.com/sp00nznet/neogeorecomp).

> **Distribuição exclusiva de código-fonte (Bring-Your-Own-ROM):** este repositório publica o código-fonte revisado, recompiladores estáticos, patches de submódulos, artes originais de interface e scripts reproduzíveis de compilação. Não distribuímos ROMs comerciais, arquivos BIOS, código C gerado a partir de ROMs nem executáveis `.cia`/`.3dsx` derivados.

## Destaques técnicos

- **Base física estável (`V9.1-HardwareFix`):** renderização de sprites e camada FIX acelerada por **PICA200 via Citro2D**, imagem **`320 × 224` Pixel Perfect `1:1`** centralizada em `400 × 240`, double buffering, `Frame Skip 1` inicial e áudio no Core 1 via OpenDSP/NDSP.
- **Motorola 68000 no ARM11:** geração estática com divisão *hot/cold* (`mslug_recomp --hot`), fallback Musashi para entradas raras e flags `-march=armv6k -mtune=mpcore -mfloat-abi=hard` + LTO.
- **Recompilador estático Z80:** [`src/z80recomp.c`](src/z80recomp.c) recompila o driver sonoro `201-m1.m1` em tempo de build com tratamento de NMI e fallback contínuo para `z80_step`.
- **Áudio YM2610 no Core 1:** síntese FM/SSG/ADPCM otimizada no `ymfm`, fila SPSC entre núcleos, `22050 Hz` estéreo e suporte a OpenDSP (com proteção `dspHook` em suspend/resume) ou `dspfirm.cdc`.
- **Acabamento visual `V9.2` (opcional):** moldura arcade decorativa em VRAM (`64 KiB` via `tex3ds`, reversível por `bezel-off.flag` ou `bezel-alt.flag`), ícone `48 × 48` e banner `256 × 128` originais para o Menu HOME.

## Validação no Old 3DS Físico (Referência `V9.1-HardwareFix`)

Testado no **Old Nintendo 3DS físico** (build `V9.1-HardwareFix`, sem overclock):

- **90.354 quadros simulados / 45.176 apresentações**, **0 falhas de apresentação gráfica** e saída limpa (`exit: 0`).
- **17,327 ms** de período médio ativo por quadro (estimativa de **~57,7 FPS** durante execução ativa; o FPS por relógio global foi menor devido a descontinuidade/pausa no log).
- **Memória antes do cleanup:** `18.850.336 B` de heap livre, `2.059.264 B` de RAM linear livre.
- Underruns residuais de áudio (`6` no boot / `386` em runtime) e cobertura de todas as missões seguem documentados em aberto. Métricas de emulador (Azahar) são separadas dos dados físicos.

Veja [Histórico Técnico e Medições](docs/DEVELOPMENT.md) e [Arquitetura do Port](docs/ARCHITECTURE.md).

## Como compilar do zero no Linux

1. Instale as ferramentas Linux (`git`, `cmake`, `ninja`, `gcc`/`g++`, `python3`, `libsdl2-dev`, Python `Pillow`) e o **devkitPro / devkitARM** (`3ds-dev`: `libctru`, `citro2d`, `citro3d`, `picasso`, `tex3ds`, `3dsxtool`, `bannertool`, `makerom`).
2. Clone com submódulos e aplique os patches revisados:
   ```sh
   git clone --recursive https://github.com/Yagami-Murakami/MetalSlug-Old3DS.git
   cd MetalSlug-Old3DS
   ./scripts/apply_patches.sh
   ```
3. Valide seus próprios dumps (`mslug.zip` e `neogeo.zip`), compile o gerador Linux + testes e gere os pacotes 3DS localmente:
   ```sh
   export DEVKITPRO=/opt/devkitpro
   ./scripts/build_old3ds.sh --game-zip /caminho/para/mslug.zip --bios-zip /caminho/para/neogeo.zip --verify-frames 1801
   ```
   Consulte todos os detalhes (incluindo OpenDSP opcional e preparo do cartão SD) no [Guia de Compilação e Instalação](docs/INSTALLATION.md).

## Documentação

- [Arquitetura do Sistema (EN / PT-BR)](docs/ARCHITECTURE.md)
- [Guia de Instalação e Compilação (EN / PT-BR)](docs/INSTALLATION.md)
- [Histórico Técnico e Resultados Físicos (EN / PT-BR)](docs/DEVELOPMENT.md)
- [Referência V9.1 HardwareFix](docs/V9.1-HardwareFix.md) · [Flags Opcionais](docs/V9.1-FLAGS.md) · [Checksums ROM](docs/V9.1-ROM-SHA256SUMS.txt)
- [Relatório Visual V9.2 (EN / PT-BR)](docs/V9.2-VISUAL.md)
- [Política de Publicação](docs/PUBLICATION.md)

## Créditos e Licenças

- **Projeto original / recompilador NeoGeoRecomp:** [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) & [sp00nznet/neogeorecomp](https://github.com/sp00nznet/neogeorecomp) — Licença MIT ([`LICENSE`](LICENSE), [`LICENSES/neogeorecomp.txt`](LICENSES/neogeorecomp.txt)).
- **Musashi (68000):** Karl Stenerud — Licença MIT ([`LICENSES/Musashi.txt`](LICENSES/Musashi.txt)).
- **z80:** Nicolas Allemand (`superzazu/z80`) — Licença MIT ([`LICENSES/z80.txt`](LICENSES/z80.txt)).
- **ymfm (YM2610):** Aaron Giles — Licença BSD 3-Clause ([`LICENSES/ymfm.txt`](LICENSES/ymfm.txt)).
- **OpenDSP:** Cellenseres — Licença BSD 2-Clause ([`LICENSES/OpenDSP.txt`](LICENSES/OpenDSP.txt)).
- **Adaptação Nintendo Old 3DS e validação física:** Yagami-Murakami, com desenvolvimento assistido por IA.
