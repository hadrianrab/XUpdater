# X Updater

Homebrew para Nintendo Switch que consulta releases do Atmosphère e firmware, atualiza o pacote IndicaX e instala traduções e modificações no microSD.

## Versão 1.4.26

**Atualize e reabra o X Updater antes de escolher Atmosphère.** Confira se aparece 1.4.26. A instalação do IndicaX preserva o atualizador em execução. A nova versão reconhece aplicativos de revisões anteriores que ficaram fora do inventário. A troca exige que o caminho e o SHA-256 correspondam aos de uma cópia conhecida.

**Reabra o X Updater depois de reiniciar o console.** Ele confere os arquivos de inicialização antes de registrar a versão do IndicaX e liberar a cópia de recuperação. Se a aplicação do pacote falhar, siga as instruções na tela para restaurar a instalação anterior.

O aplicativo confere a pasta de firmware antes de abrir o Daybreak. Quando a versão esperada estiver em uso, a limpeza alcança apenas arquivos que correspondem ao registro da extração daquela atualização. Outras pastas e downloads são preservados.

O IndicaX 1.23.6.0-6 inclui a base de títulos US/en do Tinfoil Installer 23.0 R6. O X Updater verifica o SHA-256 e só instala a base se o arquivo estiver ausente ou vazio. Uma base com conteúdo é preservada, inclusive em reinstalações. O arquivo não inclui um cache de capas.

Na revisão do IndicaX, **A** instala diretamente com a limpeza de executáveis órfãos e módulos obsoletos de origem confirmada. **X** abre as opções de limpeza e mostra a estimativa de espaço por categoria. Arquivos personalizados e módulos do usuário são preservados. Os caches do Tinfoil e do Xfoil têm opções independentes e começam desativados. As escolhas valem apenas para a instalação atual.

A revisão do IndicaX informa se vai adicionar o Tinfoil Installer, substituir o Installer 15.0 ou o Applet conhecido, ou manter o NRO existente. Lojas, preferências e backups permanecem no cartão. O IndicaX 1.23.6.0-6 inclui o Installer 23.0 R6. O atualizador não altera o aplicativo já instalado no HOME.

O Sphaira e o DBI são atualizados junto com o plugin de vídeo e a tradução, respectivamente. Uma cópia personalizada de um desses arquivos preserva o conjunto correspondente.

A opção **Atmosphère** distingue atualização recomendada, reinstalação opcional, versão local mais nova e versão desconhecida. Pressione **Y** para consultar novamente. Veja o [guia do aplicativo](x-updater/LEIA-ME.md) e as [versões publicadas](https://github.com/hadrianrab/XUpdater/releases).

A tela inicial mostra o pacote instalado, o firmware atual, a versão do Atmosphère, o limite de firmware e o espaço livre. O catálogo do IndicaX seleciona a maior versão estável publicada, considerando também o número da revisão.

Reinstalar a mesma versão substitui os arquivos gerenciados do pacote para permitir reparos e preserva as configurações e os dados pessoais considerados pelo atualizador. Ao atualizar para uma versão mais recente, o aplicativo substitui apenas os arquivos que mudaram. A limpeza de firmware preparado ocorre depois que a próxima abertura confirma a instalação pelo Daybreak.

## Arquivos para download

- `x-updater.nro` — aplicativo para instalação manual.
- `X-Updater-1.4.26.zip` — pacote para a instalação inicial no microSD.
- `X-Updater-1.4.26-source.zip` — código-fonte e licenças.

A release inclui um arquivo `.sha256` para cada download acima. O pacote completo está na [release mais recente do IndicaX](https://github.com/hadrianrab/IndicaX/releases/latest).

O projeto usa a licença GPL-2.0-only. Consulte o arquivo `LICENSE` e os avisos das dependências incluídas.
