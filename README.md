# X Updater

Aplicativo homebrew para Nintendo Switch para obter pacotes IndicaX, preparar firmware para o Daybreak e baixar traduções e modificações do catálogo próprio.

## Versão atual

A versão estável mais recente é **1.4.4**. O canal de atualizações consulta as releases deste repositório.

Na atualização do Atmosphère, os arquivos críticos são preparados com sufixo `.aio` e aplicados pelo payload auxiliar antes do boot do sistema. O X Updater detecta o modelo do console: usa a reinicialização RCM nos modelos Erista e prepara a cadeia de payload para os modelos Mariko. A troca mantém uma cópia temporária do arquivo anterior e interrompe a sequência se não puder aplicar os arquivos com segurança.

O pacote IndicaX e o X Updater estão sob GPL-2.0-only a partir das versões 1.0.13 e 1.4.4. O código-fonte correspondente e os avisos das dependências acompanham a release do X Updater.

## Releases

- `x-updater.nro`: atualização pelo aplicativo ou carregamento manual.
- `X-Updater-1.4.4.zip`: instalação inicial no microSD.
- `X-Updater-1.4.4-source.zip`: código-fonte correspondente e licenças.
- O pacote completo IndicaX é publicado em [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases).