# Checks that nothing private or unintended ships in a release.
#
#   -Staged            the files staged for commit (the pre-commit hook)
#   -Revision <rev>    every file in a commit, i.e. the source archive (CI, prepare-release)
#   -Binary <paths>    built binaries: no embedded local build or user-profile paths
#
# Tracked files must not contain agent prompts or agent configuration, build outputs or
# third-party binaries, private settings, secrets, e-mail addresses, absolute user-profile
# paths, or the names of this machine's user, computer or workspace folder. A line can opt
# out of the content checks with the marker "release-hygiene: allow" and a stated reason.
#
# Exits with code 1 and lists every problem when anything is found.
[CmdletBinding(DefaultParameterSetName='Revision')]
param(
    [Parameter(ParameterSetName='Staged',Mandatory=$true)][switch]$Staged,
    [Parameter(ParameterSetName='Revision')][string]$Revision='HEAD',
    [string[]]$Binary=@()
)
$ErrorActionPreference='Stop'
$repoRoot=Split-Path -Parent $PSScriptRoot
$problems=[Collections.Generic.List[string]]::new()

# Tracked files that are deliberately kept although they match a rule below.
$allowedPaths=@(
    'PalleteEditor/data01/RF-Original_MF.pal',    # upstream sample palette
    'PalleteEditor/data01/3.7.20.tbl',            # upstream table sample
    'PalleteEditor/data01/image_palette-editor.jpg',
    'PalleteEditor/icon.ico'
)
# Vendored third-party sources: exempt from the e-mail rule only (authors' contact lines).
$vendored='^(PalleteEditor|DllEditor/PalleteEditor)/Include/'

$pathRules=[ordered]@{
    'prompt or task-brief file'='(?i)(^|/)[^/]*prompt[^/]*$'
    'agent configuration'='(?i)(^|/)(AGENTS|CLAUDE|GEMINI|COPILOT|CODEX)\.md$|(?i)(^|/)\.(claude|codex|cursor|aider[^/]*|continue|windsurf)(/|$)'
    'build output or binary'='(?i)\.(dll|exe|lib|exp|pdb|obj|ilk|idb|so|dylib|a|pyc|pyo|bin|gfs|zip|7z|rar|tar|gz|msi)$|(?i)(^|/)(__pycache__|build|dist|x64|Release|Debug)/'
    'private settings or palette'='(?i)(^|/)(PaletteEditorConfig|PaletteEditorDLLConfig)\.json$|(?i)\.(pal|tbl)$|(?i)(^|/)persistence-test-files/'
    'secret material'='(?i)(^|/)\.env(\.|$)|(?i)\.(pem|key|pfx|p12|snk|keystore)$|(?i)(^|/)id_(rsa|ed25519|ecdsa)'
}
$contentRules=[ordered]@{
    'absolute user-profile path'='(?i)\b[a-z]:[\\/]+(users|documents and settings)[\\/]+(?!(public|default|all users|<|\$|%|\{|\*))[^\\/\s"''<>|]+|(?<![\w.$])/(home|Users)/(?!(<|\$|\{|runner/))[a-z0-9._-]+/'
    'prompt-like text'='(?i)\b(agent|follow-up|task|system) prompt\b'
    'private key'='-----BEGIN ([A-Z]+ )?PRIVATE KEY-----'
    'access token'='\b(ghp_[A-Za-z0-9]{36}|gho_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{40,}|sk-ant-[A-Za-z0-9_-]{20,}|sk-[A-Za-z0-9]{40,}|AKIA[0-9A-Z]{16}|xox[abprs]-[A-Za-z0-9-]{10,}|AIza[0-9A-Za-z_-]{35})\b'
    'Steam ID'='\b7656119\d{10}\b'
}
$emailRule='\b[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.(com|net|org|io|me|dev|edu|gov|co|uk|de|ru|fr|jp|info|app)\b'
$emailAllowed='(?i)noreply|no-reply|@example\.(com|org|net)$|@users\.noreply\.github\.com$'

# Names that identify this machine. They are read at run time, never written into the repository.
$machineNames=@($env:USERNAME,$env:COMPUTERNAME,(Split-Path -Leaf (Split-Path -Parent $repoRoot))) |
    Where-Object {$_ -and $_.Length -ge 4 -and $_ -notmatch '^(?i)(src|source|repos|projects|desktop|documents|downloads|github|code|work|dev|home|runner|user|admin|administrator|a|s|d)$'} |
    Where-Object {$_ -ne (Split-Path -Leaf $repoRoot)} |
    Sort-Object -Unique
# On a CI runner these names describe the runner, not a developer: skip them there.
if($env:CI){$machineNames=@()}

function Test-Text([string]$path,[string]$text) {
    $lines=$text -split "`r?`n"
    for($i=0;$i -lt $lines.Count;$i++) {
        $line=$lines[$i]
        if($line -match 'release-hygiene: allow') {continue}
        foreach($rule in $contentRules.GetEnumerator()) {
            if($line -match $rule.Value) {
                # Never echo a secret into a terminal or CI log.
                $shown=if($rule.Key -in 'private key','access token'){$Matches[0].Substring(0,[Math]::Min(6,$Matches[0].Length))+'... (redacted)'}else{$Matches[0]}
                $problems.Add("${path}:$($i+1): $($rule.Key): $shown")
            }
        }
        if($path -notmatch $vendored) {
            foreach($match in [regex]::Matches($line,$emailRule)) {
                if($match.Value -notmatch $emailAllowed){$problems.Add("${path}:$($i+1): e-mail address: $($match.Value)")}
            }
        }
        foreach($name in $machineNames) {
            if($line.IndexOf($name,[StringComparison]::OrdinalIgnoreCase) -ge 0){$problems.Add("${path}:$($i+1): this machine's user, computer or workspace name ('$name')")}
        }
    }
}

# Export the files to check into a temporary folder, exactly as Git stores them.
$temp=Join-Path ([IO.Path]::GetTempPath()) ("sgpe-hygiene-"+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
Push-Location $repoRoot
try {
    if($Staged) {
        $paths=@(git diff --cached --name-only --diff-filter=ACMR -z | ForEach-Object {$_ -split "`0"} | Where-Object {$_})
        if($LASTEXITCODE -ne 0){throw 'Could not list staged files.'}
        # Passed as arguments in chunks: Windows PowerShell adds a BOM when piping to native stdin.
        for($i=0;$i -lt $paths.Count;$i+=100) {
            $chunk=$paths[$i..([Math]::Min($i+99,$paths.Count-1))]
            git checkout-index "--prefix=$temp/" -- @chunk
            if($LASTEXITCODE -ne 0){throw 'Could not export staged files.'}
        }
    } else {
        $zip="$temp.zip"
        git archive --format=zip "--output=$zip" $Revision
        if($LASTEXITCODE -ne 0){throw "Could not archive revision $Revision."}
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zip,$temp)
        Remove-Item -LiteralPath $zip
        $paths=@(Get-ChildItem -LiteralPath $temp -Recurse -File -Force | ForEach-Object {$_.FullName.Substring($temp.Length+1).Replace('\','/')})
    }
    foreach($path in $paths) {
        $file=Join-Path $temp $path
        if(!(Test-Path -LiteralPath $file -PathType Leaf)){continue}
        if($allowedPaths -contains $path){continue}
        foreach($rule in $pathRules.GetEnumerator()) {
            if($path -match $rule.Value){$problems.Add("${path}: $($rule.Key)")}
        }
        $size=(Get-Item -LiteralPath $file).Length
        if($size -gt 2MB){$problems.Add("${path}: larger than 2 MB ($size bytes)")}
        $bytes=[IO.File]::ReadAllBytes($file)
        if($bytes.Length -ge 2 -and (($bytes[0] -eq 0xFF -and $bytes[1] -eq 0xFE) -or ($bytes[0] -eq 0xFE -and $bytes[1] -eq 0xFF))) {
            # UTF-16 text such as Visual Studio resource scripts.
            $encoding=if($bytes[0] -eq 0xFF){[Text.Encoding]::Unicode}else{[Text.Encoding]::BigEndianUnicode}
            Test-Text $path $encoding.GetString($bytes,2,$bytes.Length-2)
            continue
        }
        $head=[Math]::Min($bytes.Length,8192)
        if([Array]::IndexOf($bytes,[byte]0,0,$head) -ge 0) {
            $problems.Add("${path}: binary file")
            continue
        }
        Test-Text $path ([Text.Encoding]::UTF8.GetString($bytes))
    }
    foreach($binaryPath in $Binary) {
        $bytes=[IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $binaryPath))
        $texts=@([Text.Encoding]::ASCII.GetString($bytes),[Text.Encoding]::Unicode.GetString($bytes),[Text.Encoding]::Unicode.GetString($bytes,1,$bytes.Length-1))
        foreach($text in $texts) {
            if($text.IndexOf($repoRoot,[StringComparison]::OrdinalIgnoreCase) -ge 0 -or $text -match '(?i)\b[a-z]:\\(users|documents and settings)\\[^\\\x00]+\\') {
                $problems.Add("${binaryPath}: contains a local build or user-profile path (link with /PDBALTPATH:%_PDB%)"); break
            }
            $leak=@($machineNames|Where-Object {$text.IndexOf($_,[StringComparison]::OrdinalIgnoreCase) -ge 0})
            if($leak.Count){$problems.Add("${binaryPath}: contains this machine's user, computer or workspace name"); break}
        }
    }
} finally {
    Pop-Location
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}

$scope=if($Staged){'staged files'}else{"revision $Revision"}
if($problems.Count) {
    Write-Host "Release hygiene check failed for ${scope}:" -ForegroundColor Red
    $problems | Sort-Object -Unique | ForEach-Object {Write-Host "  $_"}
    Write-Host 'Remove the file or text, add a vetted path to $allowedPaths, or mark a reviewed line with "release-hygiene: allow".'
    exit 1
}
Write-Host "Release hygiene check passed for $scope ($($paths.Count) files, $($Binary.Count) binaries)."
