# Shared by the read-only research samplers. Dot-source it, then call Select-GameProcess.
#
# Selects exactly one running SkullGirls.exe. With -GamePath (or the SGPE_GAME_PATH
# environment variable) only a process started from that exact executable qualifies,
# which keeps the samplers on an isolated test copy of the game. Without either, the
# single running SkullGirls process is used and several running copies are an error.
# Never hardcode a local installation path here: this file ships in the source archive.
function Select-GameProcess([string]$GamePath) {
    if(!$GamePath){$GamePath=$env:SGPE_GAME_PATH}
    $games=@(Get-Process SkullGirls -ErrorAction SilentlyContinue)
    if($GamePath) {
        if(!(Test-Path -LiteralPath $GamePath -PathType Leaf)){throw "Game executable not found: $GamePath"}
        $full=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $GamePath).ProviderPath)
        $games=@($games|Where-Object {$_.Path -and [string]::Equals([IO.Path]::GetFullPath($_.Path),$full,[StringComparison]::OrdinalIgnoreCase)})
        if($games.Count -ne 1){throw "Expected exactly one SkullGirls process started from $full; found $($games.Count)."}
    } elseif($games.Count -ne 1) {
        throw "Expected exactly one running SkullGirls process; found $($games.Count). Pass -GamePath (or set SGPE_GAME_PATH) to choose the test copy."
    }
    return $games[0]
}
