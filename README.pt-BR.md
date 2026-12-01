<h1 align="center">Metal Slug Native</h1>

<p align="center"><strong>Recompilação estática para o Nintendo 3DS original</strong><br>
ARM11 · PICA200 · Sem overclock</p>

<p align="center">
  <a href="docs/V9.1-HardwareFix.md"><img src="https://img.shields.io/badge/Old_3DS-Hardware_tested-48613b?style=flat-square" alt="Hardware tested"></a>
  <a href="docs/V9.2-VISUAL.md"><img src="https://img.shields.io/badge/Visual-V9.2-c89b42?style=flat-square" alt="V9.2 visual update"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-48613b?style=flat-square" alt="MIT license"></a>
  <a href="docs/PUBLICATION.md"><img src="https://img.shields.io/badge/ROMs-Bring_your_own-555555?style=flat-square" alt="Bring your own ROMs"></a>
</p>

<div align="center">

[English](README.md) · **Português (Brasil)**

</div>

<p align="center">
  <a href="assets/demo/old3ds-gameplay.gif"><img src="assets/demo/old3ds-gameplay.gif" width="400" alt="Metal Slug rodando no Nintendo 3DS físico"></a>
</p>
<p align="center"><em>Gameplay real no Old 3DS · Moldura V9.2 · 28,5 s em loop, sem áudio</em></p>

<div align="center">

[Visão geral](#-visão-geral) · [Desempenho](#-desempenho-no-hardware-real) · [Instalação](#-compilação-e-instalação) · [Documentação](#-documentação) · [Contribuir](CONTRIBUTING.md)

</div>

---

## 🎮 Visão geral

Metal Slug Native é um port não oficial de **Metal Slug (1996, Neo Geo MVS)**, adaptado para o Old Nintendo 3DS a partir de [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) e [NeoGeoRecomp](https://github.com/sp00nznet/neogeorecomp).

O objetivo é aproveitar os recursos do ARM11 de 268 MHz e da GPU PICA200 para executar o jogo com sua resolução original, áudio e jogabilidade, sem recorrer a overclock. A gravação acima foi feita no console físico, não em emulador.

> [!IMPORTANT]
> Este é um projeto de **código-fonte**, não um download do jogo pronto. Forneça seus próprios dumps legítimos de Metal Slug e do sistema Neo Geo. Não distribuímos ROMs, BIOS, código gerado a partir de ROMs ou executáveis derivados.

## ⚡ Desempenho no hardware real

<table>
  <tr>
    <td align="center"><strong>90.354</strong><br>Quadros simulados</td>
    <td align="center"><strong>0</strong><br>Falhas de apresentação</td>
    <td align="center"><strong>~57,7 FPS</strong><br>Simulação ativa estimada</td>
  </tr>
</table>

**Referência: V9.1 HardwareFix**, testada no Old 3DS físico.

| Métrica | Resultado |
| :--- | ---: |
| Quadros apresentados | 45.176 |
| Período médio ativo | 17,327 ms |
| Heap livre | 18.850.336 B |
| RAM linear livre | 2.059.264 B |
| Underruns de áudio (boot / execução) | 6 / 386 |
| Encerramento | Normal (exit: 0) |

O FPS ativo é estimado pelo período médio de quadro, pois houve uma descontinuidade no relógio global do log. Não representa 60 FPS sustentados de renderização. A cobertura de todas as missões e a redução de underruns continuam em aberto.

[Histórico e medições completas →](docs/DEVELOPMENT.md)

## 🛠️ Arquitetura e recursos

| Componente | Implementação |
| :--- | :--- |
| Motorola 68000 | Recompilação estática ARM11, divisão hot/cold, Musashi para fallback, LTO |
| Z80 | [Recompilador estático](src/z80recomp.c) com tratamento de NMI e fallback |
| GPU PICA200 | Sprites e camada FIX via Citro2D, cache de texturas, double buffering |
| Vídeo | 320 × 224 Pixel Perfect, 1:1, centralizado em 400 × 240; frame skip 1 na referência estável |
| YM2610 | FM/SSG/ADPCM via ymfm, fila SPSC e processamento no Core 1 |
| Áudio | OpenDSP/NDSP, estéreo a 22.050 Hz; alternativa dspfirm.cdc |
| V9.2 | Moldura arcade opcional (64 KiB de VRAM), novo ícone HOME de 48 × 48 e banner de 256 × 128 |

A V9.1 restaurou o backend Citro2D após os travamentos de GPU da V9 no console físico. A V9.2 acrescenta acabamento visual sem substituir essa arquitetura. O vídeo comprova a exibição da moldura; a estabilidade prolongada e as medições comparativas da V9.2 ainda precisam ser validadas.

[Arquitetura detalhada](docs/ARCHITECTURE.md) · [Correção V9.1](docs/V9.1-HardwareFix.md) · [Detalhes V9.2](docs/V9.2-VISUAL.md)

## 📦 Compilação e instalação

### 1. Pré-requisitos

Linux, Git, CMake, Ninja, GCC/G++, Python 3, Pillow e SDL2; devkitPro/devkitARM com o grupo 3ds-dev (libctru, Citro2D, Citro3D, picasso, tex3ds, 3dsxtool, bannertool, makerom). Consulte o [guia completo](docs/INSTALLATION.md) para instalação das ferramentas e OpenDSP opcional.

### 2. Clone e aplique os patches

```bash
git clone --recursive https://github.com/Yagami-Murakami/MetalSlug-Old3DS.git
cd MetalSlug-Old3DS
./scripts/apply_patches.sh
```

### 3. Compile com seus próprios dumps

```bash
export DEVKITPRO=/opt/devkitpro
./scripts/build_old3ds.sh \
  --game-zip /caminho/para/mslug.zip \
  --bios-zip /caminho/para/neogeo.zip \
  --verify-frames 1801
```

O script prepara e verifica os arquivos, gera o código localmente, executa testes e compila os pacotes 3DS. Uma compilação independente a partir de um clone limpo ainda precisa de confirmação.

### 4. Execute no Nintendo 3DS

Os arquivos CIA e 3DSX são gerados localmente em `dist/`. Copie as ROMs preparadas para `sdmc:/3ds/MetalSlug-Old3DS/roms/`. Instale o CIA com um instalador compatível, como FBI, ou execute o 3DSX pelo Homebrew Launcher em um console preparado para homebrew.

Comece sem flags antigas. Consulte o [guia de instalação](docs/INSTALLATION.md) para a estrutura do cartão SD, controles e solução de problemas.

## 📚 Documentação

| Guia | Conteúdo |
| :--- | :--- |
| [Instalação](docs/INSTALLATION.md) | Dependências, compilação e cartão SD |
| [Arquitetura](docs/ARCHITECTURE.md) | ARM11, GPU, recompiladores e áudio |
| [Histórico técnico](docs/DEVELOPMENT.md) | Evolução e benchmarks |
| [V9.1 HardwareFix](docs/V9.1-HardwareFix.md) | Correções físicas e variantes |
| [Flags](docs/V9.1-FLAGS.md) · [Checksums](docs/V9.1-ROM-SHA256SUMS.txt) | Configuração e validação dos dumps |
| [Visual V9.2](docs/V9.2-VISUAL.md) · [Demonstração](assets/demo/README.md) | Moldura, Menu HOME e gravação real |
| [Changelog](CHANGELOG.md) · [Roadmap](ROADMAP.md) | Versões e próximos objetivos |
| [Política de publicação](docs/PUBLICATION.md) | Código, licenças e distribuição |

## 🚀 Contribuições

Contribuições, relatórios de bugs e testes no hardware real são bem-vindos. Informe o modelo do console, versão, flags utilizadas e um port.log revisado. Não anexe ROMs, BIOS ou código gerado.

[Como contribuir](CONTRIBUTING.md) · [Abrir uma issue](https://github.com/Yagami-Murakami/MetalSlug-Old3DS/issues)

## 🤝 Créditos e licenças

- **Projeto original / recompilador NeoGeoRecomp:** [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) & [sp00nznet/neogeorecomp](https://github.com/sp00nznet/neogeorecomp) — Licença MIT ([`LICENSE`](LICENSE), [`LICENSES/neogeorecomp.txt`](LICENSES/neogeorecomp.txt)).
- **Musashi (68000):** Karl Stenerud — Licença MIT ([`LICENSES/Musashi.txt`](LICENSES/Musashi.txt)).
- **z80:** Nicolas Allemand (`superzazu/z80`) — Licença MIT ([`LICENSES/z80.txt`](LICENSES/z80.txt)).
- **ymfm (YM2610):** Aaron Giles — Licença BSD 3-Clause ([`LICENSES/ymfm.txt`](LICENSES/ymfm.txt)).
- **OpenDSP:** Cellenseres — Licença BSD 2-Clause ([`LICENSES/OpenDSP.txt`](LICENSES/OpenDSP.txt)).
- **Adaptação Nintendo Old 3DS e validação física:** Yagami-Murakami, com desenvolvimento assistido por IA.

Metal Slug e Neo Geo são marcas da SNK Corporation; Nintendo 3DS é uma marca da Nintendo. Projeto de fãs não oficial.
