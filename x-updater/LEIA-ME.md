# X Updater 1.4.21

Extraia o ZIP na raiz do microSD. Abra **X Updater** pelo Homebrew Menu. O caminho padrão é `switch/x-updater/x-updater.nro`.

Ao abrir, o aplicativo procura uma release pública e estável mais nova no repositório **hadrianrab/XUpdater**. Quando encontra um NRO compatível, mostra a versão instalada e a disponível. Pressione **A** para baixar a nova versão ou **B** para continuar. A troca acontece em duas etapas: a versão baixada é validada sem alterar o app em uso; depois, o X Updater abre essa cópia temporária e, já com ela em execução, prepara e verifica os arquivos de instalação antes de trocar o caminho principal. O NRO anterior fica em `switch/x-updater/x-updater.nro.bak`. Se a etapa final falhar, a cópia temporária continua em execução e o backup anterior é preservado. A lista do pacote IndicaX escolhe dinamicamente a maior versão numérica publicada, incluindo a revisão, sem fixar um número de release. Após instalar um pacote, o ZIP usado e seu checksum são removidos junto com os caches antigos.

## Verificar a versão do IndicaX

Abra **Atmosphère** para comparar a versão do pacote registrada em `indicax.txt` com a última versão estável encontrada na fonte selecionada. A comparação considera a revisão numérica do IndicaX. A tela **Status do console** mostra separadamente a versão do Atmosphère em execução.

- **Atualização recomendada** indica que a versão disponível é mais nova. Pressione **A** para baixar e revisar os arquivos antes de instalar.
- **Você já tem a versão mais recente** permite baixar de novo para reparar a instalação.
- Se o microSD tiver uma versão mais nova, o download da anterior fica bloqueado. Se a versão local estiver ausente ou inválida, o aplicativo avisa e permite revisar o pacote sem recomendar a atualização.

Use **Y** para consultar novamente e **B** para voltar. Antes de um novo download, o aplicativo verifica o espaço para a parte restante do ZIP. A instalação verifica separadamente o espaço para extrair os arquivos e manter o backup.

## Ajuste do Tinfoil no IndicaX

A versão 1.4.21 reconhece o Applet oficial 20.0 v2 no caminho `switch/tinfoil/tinfoil.nro`. A revisão do pacote avisa quando a atualização automática e o download de ícones serão pausados. Só os valores numéricos existentes em `options.json` são ajustados. O original fica em `options.json.indicax-v1.bak` na mesma pasta. Enquanto o backup existir, uma reinstalação respeitará as preferências posteriores. Se ainda não houver perfil, o Tinfoil poderá criar o próprio arquivo.

A limpeza só retira a antiga cópia do Applet se ela for idêntica e o arquivo temporário de títulos se estiver vazio. Configurações não reconhecidas, outro executável personalizado e os cadastros de fontes são preservados. A recuperação de instalação interrompida inclui essas mudanças. Para testar, ative o modo avião, segure R ao abrir um jogo e escolha **Tinfoil** pelo Sphaira. Em um console, o Tinfoil abriu com Wi-Fi mesmo após reiniciar. Ainda há relatos de fechamento ao iniciar downloads da loja Xfoil.

## Status do console

A primeira tela mostra a versão do pacote IndicaX instalado, o firmware atual, a versão ativa do Atmosphère, o limite de firmware declarado pelo Atmosphère e o espaço livre no microSD. Pressione **A** para abrir as categorias. No menu, pressione **Y** para voltar ao status.

## Canais

Na tela inicial, navegue pelas categorias com o direcional ou o analógico esquerdo e abra a opção selecionada com **A**. Use **B** para voltar e **+** para sair.

| Canal | Fonte padrão | Resultado |
| --- | --- | --- |
| Baixar Atmosphère (IndicaX) | [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases) | Seleciona a maior versão numérica disponível do pacote IndicaX, incluindo a revisão do pacote. Depois do download, use **A** na tela de revisão para instalar. |
| Baixar firmware | [THZoria/NX_Firmware](https://github.com/THZoria/NX_Firmware/releases) | Antes do download, consulta o Atmosphère ativo e bloqueia firmwares acima do limite de suporte declarado por ele. Prepara os NCAs em `/firmware/<versão>`; depois do download, pressione **A** para abrir o Daybreak diretamente nessa pasta. |
| Modificações | Catálogo X Updater | Mostra autor, versão e página do projeto. Salva os ZIPs e IPS verificados em `switch/x-updater/downloads/modificacoes/`. |
| Traduções | Catálogo X Updater | Mostra autor, versão e página do projeto. Salva os ZIPs e 7z verificados em `switch/x-updater/downloads/traducoes/`. |
| Atualizar X Updater | hadrianrab/XUpdater | Consulta manualmente a mesma fonte usada na verificação ao abrir. |

Downloads parciais interrompidos são mantidos para retomada por até 24 horas. Na abertura do app, parciais mais antigos são removidos automaticamente. O prazo usa o horário de modificação no microSD e continua valendo após atualizar o X Updater.

Em **Modificações** ou **Traduções**, pressione **A** para ver o autor, as instruções e a fonte. Quando houver download direto, pressione **A** novamente para baixar o arquivo. O aplicativo confere o SHA-256 e salva o patch para instalação manual. Nos demais itens, a página indicada reúne o download e as instruções. As traduções aparecem em uma única lista; modificações podem ter páginas.

Ao reinstalar a mesma versão, todos os arquivos gerenciados do pacote são substituídos para reparar falhas; configurações pessoais e dados preservados permanecem intactos. Atualizações para uma versão mais nova continuam gravando apenas os arquivos diferentes. Após a instalação concluída, os ZIPs baixados do pacote IndicaX são removidos automaticamente. Depois de confirmar e concluir uma atualização de firmware pelo Daybreak, os pacotes de firmware já aplicados e seus downloads antigos são limpos na próxima abertura do X Updater. Uma interrupção preserva os arquivos necessários para recuperação.

A instalação do pacote IndicaX preserva configurações locais, o estado de inicialização dos sysmodules existentes e os diretórios `Nintendo` e `emuMMC`. Os arquivos críticos do Atmosphère são preparados com sufixo `.aio`; o app reinicia por um payload auxiliar que aplica esses arquivos antes do próximo boot. Em modelos Mariko, o app prepara a cadeia de payload e reinicia pelo método correspondente. Se a reinicialização não puder começar, o app limpa os temporários e permite tentar novamente. Não desligue o console nem remova o microSD durante essa etapa.

Antes de baixar e preparar um firmware, o app consulta o limite de compatibilidade informado pelo Atmosphère em execução. Se o firmware selecionado exceder esse limite, o download é bloqueado e o app orienta atualizar o pacote IndicaX/Atmosphère. O Daybreak ainda apresenta os próprios avisos antes da instalação.

As fontes padrão são `hadrianrab/IndicaX` para os pacotes e `THZoria/NX_Firmware` para firmware. Se um `repos.ini` antigo apontar para uma fonte sem releases compatíveis, o app tenta automaticamente a fonte padrão na primeira página. Para configurar outros repositórios, copie `repos.exemplo.ini` para `repos.ini` em `switch/x-updater/` e preencha `proprietario/repositorio`. A autoatualização permanece vinculada a **hadrianrab/XUpdater**.

## Editar o catálogo próprio

Selecione um jogo com **A** e pressione **A** novamente para abrir a confirmação. A confirmação mostra o jogo e o requisito declarado para o arquivo, quando a fonte identifica uma versão compatível. A versão do patch e a versão do jogo são campos distintos. Em itens sem evidência de compatibilidade aparece **Não confirmada**.

Itens com download no catálogo remoto podem usar arquivos compartilhados no Google Drive. O aplicativo verifica tamanho e SHA-256 antes de concluir o download.

O catálogo acompanha o aplicativo e pode ser consultado sem conexão. Para substituir a lista no console, salve o JSON editado em `switch/x-updater/catalogo.json`. Para atualizar pela internet, publique `catalogo.json` na raiz da branch `main` de um repositório público e configure `catalogo=proprietario/repositorio` em `repos.ini`. O app tenta o catálogo remoto do XUpdater por padrão. Se necessário, usa o arquivo do microSD ou o catálogo incorporado. As chaves `modificacoes` e `traducoes` continuam aceitando um repositório de releases separado por categoria.

Cada item tem `title`, `author`, `version`, `source` e um campo opcional `note`. Para habilitar o download, inclua `download` com `file`, `url`, tamanho em bytes e `sha256`. Use anexos da release do autor, IPS no GitHub ou uma URL individual do Drive no formato `https://drive.usercontent.google.com/download?id=ID&export=download&confirm=t`. O catálogo não carrega imagens.

## Publicar releases

| Repositório | Publicação esperada |
| --- | --- |
| hadrianrab/XUpdater | Uma release pública estável com tag `v1.4.0` ou equivalente numérico e o binário anexo **`x-updater.nro`**. Anexe também o ZIP de instalação para quem vai instalar pela primeira vez. A versão dentro do NRO deve bater com a tag. |
| hadrianrab/IndicaX | Uma release pública para cada versão com o pacote completo anexo, por exemplo **`IndicaX-1.0.2.zip`**, contendo `indicax.txt` na raiz. |
| Catálogo de firmware alternativo | Uma release pública por versão, com tag numérica, por exemplo `23.5.0`, e um ZIP com os arquivos `.nca` do firmware. |
| Catálogos alternativos por categoria | Releases públicas usando as tags `modificacoes` e `traducoes`, com anexos `mod-nome.zip` e `traducao-nome.zip`, respectivamente. |

Anexe os binários à seção **Assets** da release. O GitHub fornece o digest SHA-256 dos anexos pela API. Um item fica disponível no app assim que a release pública e o digest aparecem na consulta.

## Atualização e recuperação

O aplicativo reutiliza arquivos baixados anteriormente quando o tamanho e o SHA-256 conferem. Ao atualizar o pacote, compara os arquivos do ZIP com os já presentes no cartão e ignora os idênticos. Para recuperação, o app mantém o registro transacional em `switch/x-updater/transaction/` e oferece restauração quando detecta uma atualização interrompida.

O app prepara os arquivos antes de modificar a instalação e oferece restauração quando detecta uma atualização interrompida. Se o Homebrew Menu não abrir após uma interrupção, os arquivos anteriores ficam em `switch/x-updater/transaction/backup/`, organizados conforme a raiz do cartão. Para preparar firmwares, reserve espaço para o ZIP temporário e os arquivos extraídos.

## Código-fonte

Instale `devkitARM`, `switch-dev`, `switch-curl` e `switch-zlib` da devkitPro. Compile o helper com `make -C third_party/aiosu-rcm` e depois rode `make` em `x-updater/`. O build inclui `cacert.pem` no ROMFS para validar os certificados HTTPS. Atualize esse bundle antes de publicar uma nova versão. Altere `source/version.h` antes de compilar uma nova versão do NRO. O emblema do IndicaX está em `icon.jpg`.

Para rodar as verificações host de catálogo, instalação, recuperação e caminhos ZIP, execute `python3 tests/run_host_checks.py` em `x-updater/`. A CI do GitHub Actions roda essas verificações e compila o NRO com a imagem oficial devkitPro; o arquivo gerado fica disponível como artefato da execução.

Após editar o `catalogo.json` do projeto, execute `tools/embed-catalog.ps1` antes de compilar para atualizar a cópia incorporada.

A tipografia da interface é [Inter](https://github.com/rsms/inter), distribuída sob a SIL Open Font License 1.1. O arquivo de licença acompanha o ZIP. Para regenerar o atlas em Windows, execute `tools/make-ui-assets.ps1 -FontPath InterVariable.ttf` com a fonte Inter original.

Os canais consultam a [API de releases do GitHub](https://docs.github.com/en/rest/releases).

Bibliotecas incluídas no código-fonte

- [miniz 3.0.2](https://github.com/richgel999/miniz/tree/3.0.2)
- [SHA-256 de crypto-algorithms](https://github.com/B-Con/crypto-algorithms)
- [cJSON 1.7.19](https://github.com/DaveGamble/cJSON/tree/v1.7.19)
- [libcurl para Switch](https://github.com/devkitPro/pacman-packages/tree/master/switch/curl) e [licença do zlib](https://zlib.net/zlib_license.html)

## Progresso detalhado

Durante downloads, o aplicativo mostra quantidade baixada e restante, total, porcentagem, velocidade média e estimativa de tempo. A instalação do IndicaX exibe a verificação SHA-256, a extração por arquivo e a aplicação transacional. Firmware, traduções e modificações também mostram a fase atual e o arquivo em processamento. A instalação agrupa a sincronização do microSD para evitar a espera de uma gravação forçada após cada arquivo.
