# Código-fonte e licenças — X Updater 1.4.19

O código desta versão acompanha o executável distribuído. O projeto está sob
GPL-2.0-only. Consulte `LICENSE` e os avisos em `third_party/` para os
componentes incorporados.

## Compilação

1. Instale devkitPro com `devkitA64`, libnx, libcurl e portlibs do Switch.
2. Compile o payload auxiliar em `third_party/aiosu-rcm/` com devkitARM.
3. Copie `output/aio_rcm.bin` para `build/romfs/app_rcm.bin`.
4. Execute `build-x-updater-windows.ps1` com PowerShell para gerar o NRO.

O payload auxiliar é usado apenas na atualização do Atmosphère. No boot
prévio, troca os arquivos `.aio` e só então encaminha o carregamento ao payload
de boot. A licença e o código-fonte correspondente estão incluídos.
