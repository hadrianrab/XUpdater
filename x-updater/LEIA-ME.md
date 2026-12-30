# X Updater 1.4.26

Extraia o ZIP na raiz do microSD. Abra **X Updater** pelo Homebrew Menu. O caminho padrão é `switch/x-updater/x-updater.nro`.

Ao abrir, o aplicativo procura uma release pública e estável mais nova no repositório **hadrianrab/XUpdater**. Quando encontra um NRO compatível, mostra a versão instalada e a disponível. Pressione **A** para baixar a nova versão ou **B** para continuar. A troca acontece em duas etapas: a versão baixada é validada sem alterar o app em uso; depois, o X Updater abre essa cópia temporária e, já com ela em execução, prepara e verifica os arquivos de instalação antes de trocar o caminho principal. O NRO anterior fica em `switch/x-updater/x-updater.nro.bak`. Se a etapa final falhar, a cópia temporária continua em execução e o backup anterior é preservado. A lista do pacote IndicaX escolhe dinamicamente a maior versão numérica publicada, incluindo a revisão, sem fixar um número de release. Após a confirmação do pacote, somente o ZIP do IndicaX usado e conferido pelo aplicativo e seu arquivo de verificação correspondente podem ser removidos.

## Verificar a versão do IndicaX

Abra **Atmosphère** para comparar a versão do pacote registrada em `indicax.txt` com a última versão estável encontrada na fonte selecionada. A comparação considera a revisão numérica do IndicaX. A tela **Status do console** mostra separadamente a versão do Atmosphère em execução.

- **Atualização recomendada** indica que a versão disponível é mais nova. Pressione **A** para baixar e revisar os arquivos antes de instalar.
- **Você já tem a versão mais recente** permite baixar de novo para reparar a instalação.
- Se o microSD tiver uma versão mais nova, o download da anterior fica bloqueado. Se a versão local estiver ausente ou inválida, o aplicativo avisa e permite revisar o pacote sem recomendar a atualização.

Use **Y** para consultar novamente e **B** para voltar. Antes de um novo download, o aplicativo verifica o espaço para a parte restante do ZIP. A instalação verifica separadamente o espaço para extrair os arquivos e manter o backup.

## Limpeza do IndicaX

Na revisão do pacote, pressione **A** para instalar diretamente. A instalação padrão remove os aplicativos e overlays órfãos e os módulos obsoletos identificados como originais do IndicaX. Os caches do Tinfoil e do Xfoil ficam intactos.

Pressione **X** se quiser consultar a quantidade de arquivos por categoria, ver o espaço estimado ou alterar as opções de limpeza. Use **↑** ou **↓** para navegar, **A** para ativar ou desativar a categoria e **B** para voltar à revisão mantendo as escolhas. A limpeza só começa quando você confirma a instalação com **A** na revisão. Para cancelar a atualização, pressione **B** na revisão.

| Categoria | Padrão por atualização | Alcance |
|---|---|---|
| Aplicativos e overlays órfãos | Ativada | Executáveis NRO e OVL originais do IndicaX que saíram do pacote |
| Módulos obsoletos | Ativada | Arquivos originais de módulos retirados do pacote, sem personalizações detectadas |
| Cache do Tinfoil | Desativada | Apenas `switch/tinfoil/icons.db` e `switch/tinfoil/db/titles.US.en.json.tmp` |
| Cache do Xfoil | Desativada | Apenas os arquivos `catalog-cache-1.json` a `catalog-cache-4.json` em `switch/xfoil` |

As escolhas valem para esta instalação. Limpar os catálogos exige baixá-los de novo. Fontes, preferências, downloads, jogos, backups, perfis e arquivos do macOS ficam fora dessas categorias. O tamanho indicado soma os arquivos selecionados. O espaço real disponível também depende do tamanho dos arquivos novos e dos temporários da atualização.

O X Updater compara o pacote recebido com o inventário de arquivos gerenciados em `switch/x-updater/indicax.inventory`. Na primeira atualização sem inventário, ele reconhece o IndicaX 1.23.5.0-16, 1.23.5.0-17 e 1.23.6.0-1 a -6 por versão e SHA-256 do `atmosphere/package3`. Se a versão, a base ou o inventário não puderem ser confirmados, ele mantém os aplicativos e módulos existentes durante a limpeza. A atualização do sistema ainda pode substituir o Atmosphère.

O atualizador confere o SHA-256 dos executáveis antes de removê-los. Um módulo com executável desconhecido, arquivo modificado ou conteúdo adicional fica fora da remoção. Durante a instalação, os arquivos selecionados são movidos para a área de recuperação. Se houver interrupção, use a opção de restauração ao reabrir o aplicativo. A cópia temporária é descartada ao concluir a transação.

## Aplicativos com arquivos associados

Ao atualizar ou reinstalar o IndicaX, o X Updater também reconhece aplicativos de revisões anteriores que ficaram fora do inventário. Ele compara o caminho e o SHA-256 com os originais do IndicaX até a versão indicada no cartão. Essa regra só vale para substituir arquivos do pacote e não amplia a limpeza.

O DBI e a tradução PT-BR são atualizados juntos, assim como as duas cópias do Sphaira e o plugin de vídeo. Um arquivo personalizado preserva todo o conjunto. As configurações pessoais e o estado de inicialização do sys-con permanecem no cartão.

## Tinfoil Installer e perfil

O IndicaX 1.23.6.0-6 inclui a base de títulos US/en do Tinfoil Installer 23.0 R6. O X Updater verifica o SHA-256 e só instala a base se o arquivo estiver ausente ou vazio. Uma base com conteúdo é preservada, inclusive em reinstalações. O arquivo não inclui um cache de capas.

**Atualize e reabra o X Updater antes de aplicar o IndicaX.** Confira se aparece 1.4.26 no canto superior. A instalação do pacote preserva o próprio X Updater que está em execução.

A revisão mostra o que vai acontecer com `switch/tinfoil/tinfoil.nro`. Se faltar, o aplicativo adiciona o Installer 23.0 R6. Ele também substitui o Installer 15.0 do IndicaX -1 e o Applet do -2 quando o SHA-256 é idêntico ao original. A revisão identifica o Installer atual. Um NRO desconhecido ou personalizado fica intacto. Um ZIP antigo não pode restaurar o Applet nem o Installer 15.0.

O perfil mantém as lojas, as preferências de ícones e atualização automática, as bases e os backups. A limpeza de cache exige seleção explícita. O aplicativo não restaura opções alteradas nas versões anteriores. Se a revisão anunciar uma substituição, ela afeta o NRO do cartão. O aplicativo já instalado no HOME permanece separado.

Se já existe um ícone funcional, abra-o diretamente. Caso contrário, execute o Installer uma vez e volte ao HOME. O IndicaX 1.23.6.0-6 distribui o Installer 23.0 R6. A versão do instalador e a do aplicativo instalado podem ser diferentes. Não ignore alertas de integridade.

A atualização completa do IndicaX inclui o Atmosphère oficial. Em um cartão com o Atmosphère-CNX, ela muda também o ambiente de execução. Use outro cartão para validar essa combinação antes de substituir um ambiente funcional.

## Status do console

A primeira tela mostra a versão do pacote IndicaX instalado, o firmware atual, a versão ativa do Atmosphère, o limite de firmware declarado pelo Atmosphère e o espaço livre no microSD. Pressione **A** para abrir as categorias. No menu, pressione **Y** para voltar ao status.

## Canais

Na tela inicial, navegue pelas categorias com o direcional ou o analógico esquerdo e abra a opção selecionada com **A**. Use **B** para voltar e **+** para sair.

| Canal | Fonte padrão | Resultado |
| --- | --- | --- |
| Baixar Atmosphère (IndicaX) | [hadrianrab/IndicaX](https://github.com/hadrianrab/IndicaX/releases) | Seleciona a maior versão numérica disponível do pacote IndicaX, incluindo a revisão do pacote. Depois do download, use **A** na tela de revisão para instalar. |
| Baixar firmware | [THZoria/NX_Firmware](https://github.com/THZoria/NX_Firmware/releases) | Antes do download, consulta o Atmosphère ativo e bloqueia firmwares acima do limite de suporte declarado por ele. Prepara os arquivos em uma pasta exclusiva dentro de `/firmware`. Pressione **A** para conferir a pasta e abrir o Daybreak. |
| Modificações | Catálogo X Updater | Mostra autor, versão e página do projeto. Salva os ZIPs e IPS verificados em `switch/x-updater/downloads/modificacoes/`. |
| Traduções | Catálogo X Updater | Mostra autor, versão e página do projeto. Salva os ZIPs e 7z verificados em `switch/x-updater/downloads/traducoes/`. |
| Atualizar X Updater | hadrianrab/XUpdater | Consulta manualmente a mesma fonte usada na verificação ao abrir. |

Se um download for interrompido, o app tenta aproveitar o parcial na próxima tentativa. Na abertura, apenas parciais registrados pelo X Updater, sem mudança de tamanho ou data por pelo menos 24 horas, são removidos. Parciais antigos sem registro são preservados.

Em **Modificações** ou **Traduções**, pressione **A** para ver o autor, as instruções e a fonte. Quando houver download direto, pressione **A** novamente para baixar o arquivo. O aplicativo confere o SHA-256 e salva o patch para instalação manual. Nos demais itens, a página indicada reúne o download e as instruções. As traduções aparecem em uma única lista; modificações podem ter páginas.

### Como concluir a atualização do IndicaX

Uma atualização grava os arquivos diferentes. Reinstalar a mesma versão regrava os arquivos gerenciados para reparar falhas. O aplicativo preserva configurações locais, o estado de inicialização de módulos existentes e os diretórios `Nintendo` e `emuMMC`.

1. Atualize o próprio X Updater antes de aplicar o pacote. A atualização do IndicaX mantém o aplicativo que está em execução.
2. O aplicativo prepara os arquivos críticos do Atmosphère com sufixo `.aio`. O auxiliar de inicialização aplica a troca durante o reinício. Mantenha o microSD no console e aguarde o processo.
3. **Reabra o X Updater após reiniciar.** Ele verifica os componentes de inicialização antes de registrar a versão instalada e concluir a limpeza. Até lá, mantenha o ZIP e a pasta `switch/x-updater/transaction`.
4. Se o aplicativo oferecer a restauração, use **A** e reinicie após a conclusão. Um arquivo inesperado encontrado no lugar de um componente do Atmosphère pode ser guardado em `switch/x-updater/recovery/<número>/`. Se o registro estiver ilegível ou o console não iniciar, preserve o cartão e a cópia de segurança.

### Firmware e Daybreak

O app registra a extração em `switch/x-updater/firmware-cache`. Antes de reutilizar uma pasta, confere a origem, a lista de arquivos, os tamanhos e o SHA-256 de cada arquivo. Se já houver uma pasta sem registro válido ou com conteúdo diferente, a nova extração usa um nome disponível, por exemplo `/firmware/23.6.0-xu1`. Use o caminho indicado na tela.

Na próxima abertura, se a versão do sistema tiver avançado para o destino registrado, o app remove somente os arquivos daquela extração que continuam idênticos. Arquivos extras, outras versões e downloads antigos permanecem no cartão.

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
