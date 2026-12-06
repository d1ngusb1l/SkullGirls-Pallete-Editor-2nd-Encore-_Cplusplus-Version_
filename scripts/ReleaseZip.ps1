# Shared by the packaging scripts. Dot-source it, then call New-ReleaseZip.
#
# Windows PowerShell 5.1's Compress-Archive stores folder entries with backslashes
# (line-shader\lines.bin), which the ZIP format does not allow and some extractors turn
# into literal file names. This writes every entry with forward slashes instead.
# Each path becomes a top-level entry: a file by its name, a folder with its contents.
function New-ReleaseZip([string[]]$Paths,[string]$Destination) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $Destination=[IO.Path]::GetFullPath($Destination)
    if(Test-Path -LiteralPath $Destination){Remove-Item -LiteralPath $Destination -Force}
    $zip=[IO.Compression.ZipFile]::Open($Destination,[IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach($path in $Paths) {
            $item=Get-Item -LiteralPath $path
            if($item.PSIsContainer) {
                foreach($file in Get-ChildItem -LiteralPath $item.FullName -Recurse -File) {
                    $relative=$file.FullName.Substring($item.FullName.TrimEnd('\','/').Length+1).Replace('\','/')
                    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,"$($item.Name)/$relative",[IO.Compression.CompressionLevel]::Optimal)
                }
            } else {
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$item.FullName,$item.Name,[IO.Compression.CompressionLevel]::Optimal)
            }
        }
    } finally {$zip.Dispose()}
}
