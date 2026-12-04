# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware, atualiza o pacote IndicaX e instala traduções e modificações no microSD.

## Versão atual

**1.4.19.** [Baixe a release mais recente](https://github.com/hadrianrab/XUpdater/releases/latest). A atualização do próprio aplicativo prepara e valida cópias temporárias, mantém o backup e substitui o arquivo principal depois que a nova versão abre.

A tela inicial mostra o pacote instalado, o firmware atual, a versão do Atmosphère, o limite de firmware e o espaço livre. O catálogo do IndicaX seleciona a maior versão estável publicada, considerando também o número da revisão.

Reinstalar a mesma versão substitui os arquivos gerenciados do pacote para permitir reparos e preserva as configurações e os dados pessoais considerados pelo atualizador. Ao atualizar para uma versão mais recente, o aplicativo substitui apenas os arquivos que mudaram. A limpeza de firmware preparado ocorre depois que a próxima abertura confirma a instalação pelo Daybreak.

## Arquivos para download

- `x-updater.nro` — aplicativo para instalação manual.
- `X-Updater-1.4.19.zip` — pacote para a instalação inicial no microSD.
- `X-Updater-1.4.19-source.zip` — código-fonte e licenças.

A release inclui um arquivo `.sha256` para cada download acima. O pacote completo está na [release mais recente do IndicaX](https://github.com/hadrianrab/IndicaX/releases/latest).

O projeto usa a licença GPL-2.0-only. Consulte o arquivo `LICENSE` e os avisos das dependências incluídas.
