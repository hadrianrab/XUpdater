$ErrorActionPreference = 'Stop'
$toolkit = Join-Path $PSScriptRoot 'x-updater-toolchain'
$project = Join-Path $PSScriptRoot 'x-updater'
if (!(Test-Path -LiteralPath $project)) { $project = $PSScriptRoot }
$localSdk = Join-Path $toolkit 'sdk/opt/devkitpro'
$sdk = if (Test-Path -LiteralPath $localSdk) { $localSdk } else { $env:DEVKITPRO }
if (!$sdk) { throw 'Set DEVKITPRO or provide x-updater-toolchain.' }
$libnx = Join-Path $sdk 'libnx'
$portlibs = Join-Path $sdk 'portlibs/switch'
$target = Join-Path $sdk 'devkitA64/aarch64-none-elf'
$runtimeRoot = Join-Path $sdk 'devkitA64/lib/gcc/aarch64-none-elf'
$runtime = Get-ChildItem -LiteralPath $runtimeRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
$compiler = if (Test-Path (Join-Path $toolkit 'bin/aarch64-none-elf-gcc.exe')) { Join-Path $toolkit 'bin/aarch64-none-elf-gcc.exe' } else { Join-Path $sdk 'devkitA64/bin/aarch64-none-elf-gcc.exe' }
$obj = (New-Item -ItemType Directory -Force (Join-Path $project 'build')).FullName
$romfs = (New-Item -ItemType Directory -Force (Join-Path $obj 'romfs')).FullName
$helper = Join-Path $project 'third_party/aiosu-rcm/output/aio_rcm.bin'
if (!(Test-Path -LiteralPath $helper)) { throw 'Missing pre-boot helper payload. Build x-updater/third_party/aiosu-rcm first.' }
Copy-Item -LiteralPath $helper -Destination (Join-Path $romfs 'app_rcm.bin') -Force
Copy-Item -LiteralPath (Join-Path $project 'cacert.pem') -Destination (Join-Path $romfs 'cacert.pem') -Force

$sources = @("$project/source/main.c", "$project/source/ui.c", "$project/source/update.c", "$project/source/download.c", "$project/source/catalog.c", "$project/source/content_install.c", "$project/source/reboot_payload.c",
    "$project/vendor/sha256/sha256.c", "$project/vendor/cjson/cJSON.c") +
    (Get-ChildItem "$project/vendor/miniz/*.c").FullName
$objects = foreach ($source in $sources) {
    $object = Join-Path $obj ((Split-Path $source -Leaf) + '.o')
    $arguments = @('-march=armv8-a+crc+crypto','-mtune=cortex-a57','-mtp=soft','-fPIE','-O2','-Wall','-Wextra','-ffunction-sections','-fdata-sections','-fno-lto',
        '-DNDEBUG',"-ffile-prefix-map=$project=.",
        '-D__SWITCH__','-DMINIZ_NO_TIME','-DMINIZ_NO_ARCHIVE_WRITING_APIS','-isystem',"$target/include",
        "-I$libnx/include","-I$portlibs/include","-I$project/vendor/sha256","-I$project/vendor/miniz","-I$project/vendor/cjson",'-c',$source,'-o',$object)
    & $compiler @arguments
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
    $object
}
$elf = Join-Path $obj 'x-updater.elf'
$arguments = @('-nostdlib',
    '-Wl,-pie,--no-dynamic-linker,--gc-sections,--build-id=sha1,-z,now,-z,pack-relative-relocs,-z,max-page-size=0x1000,--require-defined=main,-u,_start',
    '-T',"$libnx/switch.ld","$runtime/pic/crti.o","$runtime/pic/crtbegin.o") + $objects +
    @('-Wl,--start-group',"$portlibs/lib/libcurl.a","$portlibs/lib/libz.a","$libnx/lib/libnx.a","$target/lib/pic/libc.a","$target/lib/pic/libm.a","$target/lib/pic/libsysbase.a",
    "$runtime/pic/libgcc.a",'-Wl,--end-group',"$runtime/pic/crtend.o","$runtime/pic/crtn.o",'-o',$elf)
& $compiler @arguments
if ($LASTEXITCODE -ne 0) { throw 'Switch ELF link failed.' }

$nacp = Join-Path $obj 'x-updater.nacp'
$version = [regex]::Match([IO.File]::ReadAllText("$project/source/version.h"), '#define XU_VERSION "([0-9.]+)"').Groups[1].Value
if (!$version) { throw 'Missing release version.' }
$nacptool = if (Test-Path (Join-Path $toolkit 'nacptool.exe')) { Join-Path $toolkit 'nacptool.exe' } else { Join-Path $sdk 'tools/bin/nacptool.exe' }
$elf2nro = if (Test-Path (Join-Path $toolkit 'elf2nro.exe')) { Join-Path $toolkit 'elf2nro.exe' } else { Join-Path $sdk 'tools/bin/elf2nro.exe' }
& $nacptool --create 'X Updater' 'IndicaX' $version $nacp
if ($LASTEXITCODE -ne 0) { throw 'NACP generation failed.' }
& $elf2nro $elf (Join-Path $obj 'x-updater.nro') "--icon=$project/icon.jpg" "--nacp=$nacp" "--romfsdir=$romfs"
if ($LASTEXITCODE -ne 0) { throw 'NRO generation failed.' }
