# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware, atualiza o pacote IndicaX e instala traduções e modificações no microSD.

## Versão publicada

**1.4.21** inclui o ajuste do Tinfoil no fluxo de instalação do IndicaX. A tela de revisão avisa sobre a pausa da atualização automática e do download de ícones quando o perfil permite a mudança. O usuário pode recuperar o perfil pelo backup. A versão também compara a versão do IndicaX no cartão com a última versão estável disponível em **Atmosphère**. O aplicativo distingue atualização recomendada, reinstalação opcional, versão local mais nova e versão desconhecida. Pressione **Y** para consultar novamente. Veja o [guia do aplicativo](x-updater/LEIA-ME.md).

[Baixar a versão mais recente](https://github.com/hadrianrab/XUpdater/releases/latest). Para migrar as preferências do Tinfoil, atualize o X Updater antes de aplicar o IndicaX. A abertura com Wi-Fi foi validada em um console. O Tinfoil ainda pode fechar ao iniciar downloads da loja Xfoil.

A tela inicial mostra o pacote instalado, o firmware atual, a versão do Atmosphère, o limite de firmware e o espaço livre. O catálogo do IndicaX seleciona a maior versão estável publicada, considerando também o número da revisão.

Reinstalar a mesma versão substitui os arquivos gerenciados do pacote para permitir reparos e preserva as configurações e os dados pessoais considerados pelo atualizador. Ao atualizar para uma versão mais recente, o aplicativo substitui apenas os arquivos que mudaram. A limpeza de firmware preparado ocorre depois que a próxima abertura confirma a instalação pelo Daybreak.

## Arquivos para download

- `x-updater.nro` — aplicativo para instalação manual.
- `X-Updater-1.4.21.zip` — pacote para a instalação inicial no microSD.
- `X-Updater-1.4.21-source.zip` — código-fonte e licenças.

A release inclui um arquivo `.sha256` para cada download acima. O pacote completo está na [release mais recente do IndicaX](https://github.com/hadrianrab/IndicaX/releases/latest).

O projeto usa a licença GPL-2.0-only. Consulte o arquivo `LICENSE` e os avisos das dependências incluídas.
