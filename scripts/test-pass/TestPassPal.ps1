# Builds test .pal files (docs/PAL-FORMAT.md) from a fighter's live palette and a recipe in
# test-pass-plan.json. Dot-source it. Windows PowerShell 5.1 compatible; no game access.
#
# A recipe recolors loudly: every rule gets its own "marker" group (the last non-empty groups
# of the character, rarely seen on screen), painted one solid color, and redirects its source
# groups to it. While a rule is active the whole fighter turns that color.

# Minimal deterministic JSON writer: [ordered] dictionaries, arrays, strings, numbers, booleans, $null.
function ConvertTo-TestPassJson($Value) {
    if($null -eq $Value){return 'null'}
    if($Value -is [bool]){if($Value){return 'true'};return 'false'}
    if($Value -is [string]){
        $b=New-Object Text.StringBuilder;[void]$b.Append('"')
        foreach($c in $Value.ToCharArray()){
            if($c -eq '"' -or $c -eq '\'){[void]$b.Append('\').Append($c)}
            elseif([int]$c -lt 32){[void]$b.Append(('\u{0:x4}' -f [int]$c))}
            else{[void]$b.Append($c)}
        }
        [void]$b.Append('"');return $b.ToString()
    }
    if($Value -is [Collections.IDictionary]){
        $parts=foreach($key in $Value.Keys){(ConvertTo-TestPassJson ([string]$key))+':'+(ConvertTo-TestPassJson $Value[$key])}
        return '{'+(@($parts) -join ',')+'}'
    }
    if($Value -is [Management.Automation.PSCustomObject]){
        $parts=foreach($p in $Value.PSObject.Properties){(ConvertTo-TestPassJson $p.Name)+':'+(ConvertTo-TestPassJson $p.Value)}
        return '{'+(@($parts) -join ',')+'}'
    }
    if($Value -is [Collections.IEnumerable]){
        $parts=foreach($item in $Value){ConvertTo-TestPassJson $item}
        return '['+(@($parts) -join ',')+']'
    }
    if($Value -is [double] -or $Value -is [single] -or $Value -is [decimal]){return ([double]$Value).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}
    return ([string]$Value)
}

function Get-TestPassColor([string]$Hex){
    if($Hex -notmatch '^[0-9A-Fa-f]{6}$'){throw "Recipe color must be RRGGBB: $Hex"}
    return [uint32](0xFF000000L -bor [Convert]::ToUInt32($Hex,16))
}

# Returns @{ Bytes=[byte[]]; Version=int; Json=string; Markers=@{ruleId=band} }.
# $Palette: one entry of the recorder's palette snapshot (groupSizes, colors, lineColor, superShadowColors).
# $Recipe: a recipe object from the plan, or $null for a neutral file (live colors, no effects).
function New-TestPal($Palette,$Recipe,[uint32[]]$BaseColors) {
    $sizes=[int[]]@($Palette.groupSizes)
    $colors=[uint32[]]@($(if($BaseColors){$BaseColors}else{$Palette.colors}))
    if($colors.Count -ne ($sizes|Measure-Object -Sum).Sum){throw "Palette for $($Palette.character) has inconsistent colors."}
    $character=[string]$Palette.character
    $starts=@{};$sum=0;for($band=0;$band -lt $sizes.Count;++$band){$starts[$band]=$sum;$sum+=$sizes[$band]}
    $usable=@(for($band=1;$band -lt $sizes.Count;++$band){if($sizes[$band] -gt 0){$band}})
    $rules=@();$overlay=$null;$markers=[ordered]@{};$version=3
    if($Recipe) {
        if($Recipe.character -ne '*' -and $Recipe.character -ne $character){throw "Recipe is for $($Recipe.character), fighter is $character."}
        $recipeRules=@($Recipe.rules | Where-Object {$_})
        if($recipeRules.Count -ge $usable.Count){throw "$character has too few groups for $($recipeRules.Count) marker groups."}
        $markerBands=@();for($k=0;$k -lt $recipeRules.Count;++$k){$markerBands+=$usable[$usable.Count-1-$k]}
        $sources=@($usable | Where-Object {$markerBands -notcontains $_})
        if($Recipe.overlay) {
            $o=$Recipe.overlay
            $poolSources=$sources
            if([string]$o.sources -match '^mod:(\d+)/(\d+)$'){$mk=[int]$Matches[1];$mn=[int]$Matches[2];$poolSources=@(for($i=0;$i -lt $sources.Count;++$i){if($i % $mn -eq $mk){$sources[$i]}})}
            $pool=@($poolSources | Sort-Object @{Expression={$sizes[$_]};Descending=$true},@{Expression={$_}})
            $n=[int]$o.largest;if($n -lt 1){$n=3}
            $bands=@($pool | Select-Object -First $n | Sort-Object)
            $overlay=[ordered]@{texture=[string]$o.texture;bands=$bands;lighting=[int]$o.lighting;tintBand=0}
        }
        for($k=0;$k -lt $recipeRules.Count;++$k) {
            $r=$recipeRules[$k];$marker=$markerBands[$k];$color=Get-TestPassColor $r.color
            for($i=0;$i -lt $sizes[$marker];++$i){$colors[$starts[$marker]+$i]=$color}
            $chosen=switch -regex ([string]$r.sources){
                '^even$'{@($sources|Where-Object {$_ % 2 -eq 0})}
                '^odd$'{@($sources|Where-Object {$_ % 2 -eq 1})}
                '^mod:(\d+)/(\d+)$'{$mk=[int]$Matches[1];$mn=[int]$Matches[2];@(for($i=0;$i -lt $sources.Count;++$i){if($i % $mn -eq $mk){$sources[$i]}})}   # k-th of n disjoint shares
                default{$sources}}
            if(!$chosen){throw "$character has too few groups for rule $($r.id)."}
            $links=@(foreach($s in $chosen){,@([int]$s,[int]$marker)})
            $rule=[ordered]@{id=[string]$r.id;name=[string]$r.name;enabled=$true;links=$links;shadeMask=255;previewMode=0
                activationTag=$(if($r.tag){[string]$r.tag}else{''});legacyTrigger=''}
            if($r.predicate){
                $rule.predicate=$r.predicate
                switch([string]$r.predicate.provider){'character-resource'{$version=[Math]::Max($version,8)}'character-move'{$version=[Math]::Max($version,5)}'beowulf-hype'{$version=[Math]::Max($version,4)}'battle-stat'{$version=[Math]::Max($version,10)}}
            }
            if($r.lineEffects){$rule.lineEffects=$r.lineEffects;$version=[Math]::Max($version,7)}
            if($r.conditions){$rule.conditions=@($r.conditions);$version=[Math]::Max($version,9)}
            if($r.toggle){$rule.toggle=[ordered]@{start=@($r.toggle.start);stop=@($r.toggle.stop)};$version=[Math]::Max($version,9)}
            $rules+=$rule;$markers[[string]$r.id]=$marker
        }
    }
    if($colors[0] -shr 24){throw "$character color zero is not transparent."}
    $shadows=[uint32[]]@($Palette.superShadowColors)
    $document=[ordered]@{format='skullgirls-palette';version=$version;character=$character;groupSizes=$sizes;colors=$colors
        lineColor=[uint32]$Palette.lineColor;superShadowColors=$shadows
        effects=[ordered]@{overlay=$overlay;rainbow=$null;colorLinks=$null;transformations=$rules}}
    $json=ConvertTo-TestPassJson $document
    $payload=[Text.Encoding]::UTF8.GetBytes($json)
    $stream=New-Object IO.MemoryStream;$w=New-Object IO.BinaryWriter($stream)
    $name=[Text.Encoding]::ASCII.GetBytes($character);if($name.Count -gt 15){throw "Character identifier too long."}
    $w.Write($name);$w.Write((New-Object byte[] (16-$name.Count)))
    $w.Write([uint32]$colors.Count);$w.Write([byte]0);$w.Write([byte]0)
    for($i=1;$i -lt $colors.Count;++$i){$w.Write([uint32]$colors[$i])}
    $w.Write([uint32]$Palette.lineColor);$w.Write([uint32]$shadows[0]);$w.Write([uint32]$shadows[1])
    $w.Write([Text.Encoding]::ASCII.GetBytes("SGPEFX1"));$w.Write([byte]0)
    $w.Write([uint32]$payload.Count);$w.Write($payload);$w.Flush()
    return @{Bytes=$stream.ToArray();Version=$version;Json=$json;Markers=$markers}
}

# Replaces a file in one move so the DLL's Autoload never reads half a file.
function Write-TestPassFileAtomic([string]$Path,[byte[]]$Bytes) {
    $directory=Split-Path -Parent $Path;if($directory){New-Item -ItemType Directory -Force $directory | Out-Null}
    $temp="$Path.tmp-$PID"
    [IO.File]::WriteAllBytes($temp,$Bytes)
    if(Test-Path -LiteralPath $Path){[IO.File]::Replace($temp,$Path,[NullString]::Value)}else{[IO.File]::Move($temp,$Path)}
}

# Characters that get Autoload rows: every character a session or step assigns a recipe (or $null) to.
function Get-TestPassCharacters($PlanData) {
    return @($PlanData.sessions | ForEach-Object {$_.pals.PSObject.Properties.Name; $_.steps | ForEach-Object {if($_.pals){$_.pals.PSObject.Properties.Name}}} | Sort-Object -Unique)
}

# Writes the step's test palette for every Autoload character in the match (session "pals",
# overridden by the step's). A file is rewritten only when its bytes change, or when the step
# lists the character under "reapply", so Autoload re-applies exactly at step changes.
# The first sighting of a palette (install-test-autoload.ps1 clears old files) is cached as
# its native colors; later files start from those. Returns one log entry per file written.
function Update-TestPassPalettes($PlanData,$SessionData,$Step,[string]$SnapshotJson,[string]$AutoloadDir,[string]$BundleDir) {
    $wanted=@{}
    if($SessionData.pals){foreach($p in $SessionData.pals.PSObject.Properties){$wanted[$p.Name]=$p.Value}}
    if($Step.pals){foreach($p in $Step.pals.PSObject.Properties){$wanted[$p.Name]=$p.Value}}
    $characters=Get-TestPassCharacters $PlanData
    $snapshot=@(($SnapshotJson | ConvertFrom-Json) | ForEach-Object {$_})   # 5.1 returns a JSON array as one object
    $log=@()
    foreach($palette in $snapshot) {
        $character=[string]$palette.character
        if($characters -notcontains $character -or @($PlanData.palettes) -notcontains [int]$palette.paletteIndex){continue}
        $file=Join-Path $AutoloadDir ("{0}-p{1}.pal" -f $character,$palette.paletteIndex)
        $nativeFile=Join-Path $AutoloadDir ("native-{0}-p{1}.json" -f $character,$palette.paletteIndex)
        if(!(Test-Path -LiteralPath $nativeFile)){[IO.File]::WriteAllText($nativeFile,(ConvertTo-TestPassJson @($palette.colors)))}
        $native=[uint32[]]@(([IO.File]::ReadAllText($nativeFile) | ConvertFrom-Json) | ForEach-Object {$_})
        if($native.Count -ne @($palette.colors).Count){$native=$null}
        $recipeId=$(if($wanted.ContainsKey($character)){$wanted[$character]}else{$null})
        $recipe=$(if($recipeId){$PlanData.recipes.$recipeId}else{$null})
        if($recipeId -and !$recipe){throw "Plan refers to unknown recipe '$recipeId'."}
        $pal=New-TestPal $palette $recipe $native
        $same=(Test-Path -LiteralPath $file) -and ([Convert]::ToBase64String([IO.File]::ReadAllBytes($file)) -eq [Convert]::ToBase64String($pal.Bytes))
        if($same -and @($Step.reapply) -notcontains $character){continue}
        Write-TestPassFileAtomic $file $pal.Bytes
        if($BundleDir){Copy-Item -LiteralPath $file -Destination (Join-Path $BundleDir ("{0}-{1}" -f $Step.id,(Split-Path -Leaf $file))) -Force}
        $label=$(if($recipeId){"$recipeId (schema $($pal.Version))"}else{'neutral (no rules)'})
        Write-Host ("  Palette file: {0} palette {1} -> {2}" -f $character,$palette.paletteIndex,$label) -ForegroundColor Green
        $log+=,([ordered]@{step=$Step.id;character=$character;palette=[int]$palette.paletteIndex;recipe=$recipeId;version=$pal.Version;markers=$pal.Markers})
    }
    $present=@($snapshot | ForEach-Object {$_.character})
    foreach($c in $wanted.Keys){if($present -notcontains $c){Write-Host "  $c is not in this match; its test palette waits for the next match." -ForegroundColor DarkYellow}}
    return $log
}
