# Código-fonte e licenças — X Updater 1.4.25

O código desta versão acompanha o executável distribuído. O projeto está sob
GPL-2.0-only. Consulte `LICENSE` e os avisos em `third_party/` para os
componentes incorporados.

## Compilação

1. Instale devkitPro com `devkitA64`, libnx, libcurl e portlibs do Switch, além do devkitARM.
2. Compile o payload auxiliar com `make -C third_party/aiosu-rcm`.
3. Execute `make` em `x-updater/` ou `build-x-updater-windows.ps1` na raiz do repositório. Ambos copiam o payload e `cacert.pem` para o ROMFS antes de gerar o NRO.

O payload auxiliar é usado apenas na atualização do Atmosphère. No boot
prévio, troca os arquivos `.aio` e só então encaminha o carregamento ao payload
de boot. A licença e o código-fonte correspondente estão incluídos.

## Auxiliar de inicialização na versão 1.4.25

Esta compilação reutiliza o auxiliar da versão 1.4.19, com 103.952 bytes e SHA-256 `2f1570c6ac0fa837f3096bdb0ca53bddab792e106aa23fc8cb9c30f0e9a746fb`. O código correspondente está em `x-updater/third_party/aiosu-rcm`. O devkitARM 15.2.0 apresentou erro de link em `__end__` na recompilação do auxiliar. A versão do auxiliar incluída no RomFS foi conferida byte a byte.

A cópia de `vendor/sha256/sha256.c` usa o tipo sem sinal `WORD` antes do deslocamento de 24 bits para evitar comportamento indefinido na leitura dos blocos. Os testes de integridade usam também o SHA-256 calculado pelo Python.
