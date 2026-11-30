# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware e instala traduções e modificações no microSD.

## Versão

A release estável atual é **1.4.10**. O aplicativo procura novas versões neste repositório e oferece baixar e instalar o NRO atualizado.

A instalação da atualização do próprio aplicativo guarda a versão atual por renomeação ou cópia, valida a nova versão e restaura o arquivo anterior se a troca falhar.

O catálogo inclui requisitos de versão do jogo quando confirmados pela fonte ou pelos arquivos de cada tradução/modificação. O atualizador de Atmosphère prepara arquivos para aplicação pelo payload auxiliar antes do boot. Antes de baixar firmware, verifica o limite de HOS declarado pelo Atmosphère em execução.

## Arquivos da release 1.4.10

- `x-updater.nro`: NRO atualizado ou instalação manual.
- `X-Updater-1.4.10.zip`: instalação inicial no microSD.
- `X-Updater-1.4.10-source.zip`: fontes e licenças correspondentes.

O pacote completo IndicaX está em [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases).

O projeto está sob GPL-2.0-only. Consulte `LICENSE` e os avisos das dependências incluídas.
