$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$catalog = Get-Content "$project/catalogo.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($catalog.schema -ne 1) { throw 'Versao de catalogo invalida.' }
$json = $catalog | ConvertTo-Json -Depth 8 -Compress
$bytes = [Text.Encoding]::UTF8.GetBytes($json)
$buffer = [IO.MemoryStream]::new()
try {
    $stream = [IO.Compression.ZLibStream]::new($buffer, [IO.Compression.CompressionLevel]::Optimal, $true)
    try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
    $compressed = $buffer.ToArray()
} finally { $buffer.Dispose() }
$lines = for ($i = 0; $i -lt $compressed.Length; $i += 24) {
    $end = [Math]::Min($i + 23, $compressed.Length - 1)
    '    ' + (($compressed[$i..$end] | ForEach-Object { '0x{0:x2}' -f $_ }) -join ',') + ','
}
[IO.File]::WriteAllLines("$project/source/catalog_data.inc",
    [string[]](@("// Generated from catalogo.json by tools/embed-catalog.ps1.", "#define BUILT_IN_CATALOG_SIZE $($bytes.Length)U") + $lines),
    [Text.UTF8Encoding]::new($false))
