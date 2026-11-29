# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware e instala traduções e modificações no microSD.

## Versão

A release estável atual é **1.4.9**. O aplicativo procura novas versões neste repositório e oferece baixar e instalar o NRO atualizado.

O catálogo inclui requisitos de versão do jogo quando essa informação é confirmada pela fonte ou pelos arquivos da tradução/modificação. Antes de instalar um ZIP, o aplicativo prepara os arquivos e os coloca nos diretórios `atmosphere/contents/<Title ID>` ou `atmosphere/exefs_patches`. Também instala patches IPS e IPS32.

O atualizador de Atmosphère prepara os arquivos críticos com sufixo `.aio` para a aplicação pelo payload auxiliar antes do boot. Antes de baixar um firmware, o aplicativo verifica o limite de HOS declarado pela versão do Atmosphère em execução.

## Arquivos da release 1.4.9

- `x-updater.nro`: NRO para atualizar pelo aplicativo ou instalar manualmente.
- `X-Updater-1.4.9.zip`: instalação inicial no microSD.
- `X-Updater-1.4.9-source.zip`: fontes e licenças correspondentes.

O pacote completo IndicaX é publicado em [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases).

O projeto está sob GPL-2.0-only. Consulte `LICENSE` e os avisos das dependências incluídas.
