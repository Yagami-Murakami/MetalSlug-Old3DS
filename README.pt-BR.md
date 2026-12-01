# Metal Slug Native — Old Nintendo 3DS

[English](README.md)

Port não oficial de Metal Slug (1996) para o Nintendo 3DS original, desenvolvido a partir do projeto de recompilação estática [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) e do NeoGeoRecomp.

> **Publicação em preparação:** a documentação está disponível, mas o código-fonte revisado e o procedimento reproduzível de compilação para 3DS ainda não foram enviados. Não há download jogável neste repositório neste momento.

## Características

- Recompilação estática dos processadores Motorola 68000 e Z80 para execução ARM11, com mecanismos de fallback.
- Composição de sprites acelerada pela GPU PICA200 via Citro2D.
- Imagem original de 320 × 224, Pixel Perfect, centralizada na tela de 400 × 240.
- Síntese YM2610 com processamento no Core 1 e saída OpenDSP/NDSP.
- Sem overclock.
- Geração local de CIA e 3DSX utilizando dumps próprios.

## Teste no aparelho físico

A V9.1 HardwareFix executou 90.354 quadros simulados e 45.176 apresentações, sem falhas de apresentação gráfica e com encerramento normal. O período médio registrado foi de 17,327 ms por quadro (estimativa de 57,7 FPS durante a execução ativa). O FPS calculado pelo tempo total foi menor devido a uma descontinuidade de relógio no log. Ainda há underruns de áudio e não foi comprovada a cobertura de todas as missões.

Veja [histórico técnico](docs/DEVELOPMENT.md).

## Como preparar e executar

Após a publicação do código revisado:

1. Prepare um ambiente Linux com Git, CMake, Python 3 e devkitPro/devkitARM para Nintendo 3DS.
2. Clone o repositório com os submódulos.
3. Forneça seus próprios dumps legítimos do jogo e do sistema Neo Geo, nos conjuntos MAME mslug.zip e neogeo.zip.
4. Valide os arquivos, gere o código recompilado localmente e compile o CIA ou 3DSX. Os comandos exatos serão documentados junto com os scripts de compilação.
5. Prepare o cartão SD. Consulte o [guia de instalação](docs/INSTALLATION.md).

## Próximos passos

Publicar código auditado, preservar a V9.1, validar a moldura decorativa e o novo ícone/banner da V9.2 e melhorar o áudio e a medição de FPS.

## Créditos

Projeto original: [sp00nznet/metalslug](https://github.com/sp00nznet/metalslug) e NeoGeoRecomp. Adaptação para Nintendo 3DS e testes físicos: Yagami-Murakami, com desenvolvimento assistido por IA.

A licença MIT do código original e os avisos das dependências devem ser preservados. Metal Slug pertence aos respectivos titulares de direitos (SNK). Este é um projeto de fãs, sem associação oficial com SNK ou Nintendo. Não distribuímos ROMs, BIOS nem código ou binários derivados de ROMs. Veja a [política de publicação](docs/PUBLICATION.md).

## Referência da versão V9.1

- [Correção de hardware e variantes A/B](docs/V9.1-HardwareFix.md)
- [Flags opcionais](docs/V9.1-FLAGS.md)
- [Checksums de referência das ROMs](docs/V9.1-ROM-SHA256SUMS.txt)
- [Licença OpenDSP](LICENSES/OpenDSP.txt)
