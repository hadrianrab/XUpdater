# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware e instala traduções e modificações no microSD.

## Versão

A release estável atual é **1.4.15**. Reinstalar a mesma versão substitui todos os arquivos gerenciados do pacote para permitir reparos; configurações e dados pessoais preservados não são sobrescritos. Atualizações para uma versão mais nova continuam alterando apenas arquivos diferentes. Após instalar, o ZIP usado, seu checksum e os caches antigos de pacote são removidos. O firmware aplicado e seus downloads são removidos quando a próxima abertura confirma que o Daybreak concluiu.

A primeira tela mostra o pacote instalado, o firmware atual, a versão do Atmosphère, seu limite de firmware e o espaço livre. O catálogo de pacotes IndicaX exibe somente a versão estável mais recente. Os arquivos de firmware preparados e já aplicados pelo Daybreak, junto com seus downloads antigos, são limpos na próxima abertura do X Updater. A atualização do próprio X Updater inicia pela cópia temporária validada; só então grava a versão principal e mantém o backup anterior.

## Arquivos da release 1.4.15

- `x-updater.nro`: NRO atualizado ou instalação manual.
- `X-Updater-1.4.15.zip`: instalação inicial no microSD.
- `X-Updater-1.4.15-source.zip`: fontes e licenças correspondentes.

O pacote completo IndicaX está em [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases).

O projeto está sob GPL-2.0-only. Consulte `LICENSE` e os avisos das dependências incluídas.
