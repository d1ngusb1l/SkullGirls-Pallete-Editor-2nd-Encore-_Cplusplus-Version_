param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Fxc
)
# Builds line-effect variants of the character shaders (TiledSprite).
#   line-shader/lines.bin          lit PaletteGradient + line effects
#   line-shader/lines-dual.bin     two-texture overlay prototype + line effects
#   line-shader/lines-nolight.bin  PaletteGradientNoLight + line effects
# Every constant/sampler a native program uses is pinned to the register observed in the live
# shader (lit 4f2d54bdda78e7fd, unlit f2ea7116985d8e29), so the game's own constant uploads keep
# working. Line effects add c35-c36 and sampler s6; the two-texture variant also keeps s4-s5.
$ErrorActionPreference='Stop'
if((Get-FileHash -LiteralPath $Source).Hash -ne '33C6DC40F76EF1DA903EBEFF3D920848D19522C87535CD02E3C68C7D7DEC931B'){
    throw 'Expected the tested Windows TiledSprite pixel shader source.'
}
$native=[ordered]@{
    gPtLights=0;gDirLights=8;gPtLightInvRadii=14;gMirrored=18;gAmbientColor=19;gNormalMirrorFlipParams=20;
    gSpriteAlpha=21;gPaletteFXColor1Pct=22;gPaletteFXColor2Alpha=23;gPaletteFXColor3Pct=24;gPaletteFXColor4Alpha=25;
    gPaletteFXMaskBands=26;gShaderFeatureColumns=27;gChowderAnchorMode=28;gChowderPaletteIndex=29;gChowderBlendMode=30;
    gChowderAnchorPosition=31;gLineColor=32;gHueShiftCos=33;gHueShiftSin=34
}
$unlit=[ordered]@{
    gMirrored=0;gNormalMirrorFlipParams=1;gSpriteAlpha=2;gPaletteFXColor1Pct=3;gPaletteFXColor2Alpha=4;gPaletteFXColor3Pct=5;
    gPaletteFXColor4Alpha=6;gPaletteFXMaskBands=7;gShaderFeatureColumns=8;gChowderAnchorMode=9;gChowderPaletteIndex=10;
    gChowderBlendMode=11;gChowderAnchorPosition=12;gLineColor=13;gHueShiftCos=14;gHueShiftSin=15
}
$samplers=[ordered]@{gDiffuseTexture=0;gPaletteTexture=1;gShaderFeatureTexture=2;gChowderTexture=3}
# Text that follows each entry point's final line blend.
$litTail="`treturn _pixelOut;`n}`n`n// our new function, it's much faster!"
$unlitTail="`treturn _pixelOut;`n}`n// --------- END NO LIGHTING VERSION -------------"

function Set-Registers([string]$s,$native) {
    foreach($name in $native.Keys) {
        $pattern="(?m)^((?:uniform\s+)?(?:float|half)[1-4]?\s+$name(?:\[[^\]]*\])?)(?=\s*[;=])"
        if(-not [regex]::IsMatch($s,$pattern)){throw "Declaration for $name not found."}
        $s=[regex]::Replace($s,$pattern,('$1 : register(c'+$native[$name]+')'))
    }
    foreach($name in $samplers.Keys) {
        $declaration="uniform sampler2D $name;"
        if(-not $s.Contains($declaration)){throw "Sampler $name not found."}
        $s=$s.Replace($declaration,"uniform sampler2D $name : register(s$($samplers[$name]));")
    }
    return $s
}

function Add-TwoTextureOverlay([string]$s) {
    # Same transformation as scripts/build-overlay-preview.ps1 (tested two-texture prototype).
    $decl='uniform sampler2D gChowderTexture : register(s3);'
    if(-not $s.Contains($decl)){throw 'Chowder sampler declaration not found.'}
    $s=$s.Replace($decl,($decl+"`n"+'sampler2D gSecondOverlay : register(s4);'+"`n"+'sampler2D gOverlayBandMap : register(s5);'))
    $s=$s.Replace('float4 ChowderEffectSample(half3 worldPos)','half2 OverlayUV(half3 worldPos)')
    $a=$s.IndexOf('#if defined(ChowderTechDebug)')
    $b=$s.IndexOf('return chowderColor;',$a)
    $s=$s.Substring(0,$a)+'return chowderUV;'+$s.Substring($b+'return chowderColor;'.Length)
    $s=$s.Replace('half4 chowderColor, out half4 color','half2 chowderUV, out half4 color')
    $s=$s.Replace('float4 chowderColor = ChowderEffectSample(chowderPosAnchor);','half2 chowderColor = OverlayUV(chowderPosAnchor);')
    $s=$s.Replace('half lightingIn, out half lightingOut)','half lightingIn, float overlayTint, out half lightingOut)')
    $s=$s.Replace('float indexV = gChowderPaletteIndex *','float indexV = overlayTint *').Replace('gChowderPaletteIndex > 0','overlayTint > 0')
    $s=$s.Replace('color.rgb = ChowderEffectMix(color.rgb, chowderColor, shaderFeaturePixels[1], lighting, lighting);',@"
float2 overlaySettings = tex2D(gOverlayBandMap, float2(0.5, indexV)).rg;
    half4 chowderColor = lerp(tex2D(gChowderTexture, chowderUV), tex2D(gSecondOverlay, chowderUV), overlaySettings.r);
    color.rgb = ChowderEffectMix(color.rgb, chowderColor, shaderFeaturePixels[1], lighting, overlaySettings.g, lighting);
"@)
    return $s
}

function Add-LineEffects([string]$s,[string]$tail) {
    $anchor='// Line Color'
    if(-not $s.Contains($anchor)){throw 'Line color section not found.'}
    $s=$s.Replace($anchor,@"
// Line effects (editor). gLineFX: x texture strength, y rainbow strength, z line opacity (1 = native),
// w rainbow phase (radians). gLineFX2: x rainbow spatial frequency (radians per world unit),
// y pulse amount, z pulse phase (radians), w texture scale (world units per repeat).
uniform float4 gLineFX : register(c35);
uniform float4 gLineFX2 : register(c36);
sampler2D gLineTexture : register(s6);
float3 LineEffectColor(float3 baseColor, float3 worldPos)
{
	float3 c = baseColor;
	float2 uv = frac(worldPos.xy / max(gLineFX2.w, 1.f));
	uv.y = 1 - uv.y;
	float4 t = tex2D(gLineTexture, uv);
	c = lerp(c, t.rgb, gLineFX.x * t.a);
	float h = (gLineFX.w + (worldPos.x + worldPos.y) * gLineFX2.x) / (2 * PI);
	float3 rainbow = saturate(abs(frac(h + float3(0, 2.f/3.f, 1.f/3.f)) * 6 - 3) - 1);
	c = lerp(c, rainbow, gLineFX.y);
	return saturate(c * (1 + gLineFX2.y * sin(gLineFX2.z)));
}

$anchor
"@)
    # Only PaletteGradient's blend is followed by the PaletteGradientAlt marker comment.
    $old="`t// Apply black line, if any`n`t_pixelOut.a = max(_pixelOut.a, BlkLitNorm[0].x) * gSpriteAlpha;`n" +
        "`t_pixelOut.rgb = lerp(_pixelOut.rgb, gLineColor, BlkLitNorm[0].x); // lerp toward line color`n`t`n" +
        $tail
    $new="`t// Apply line effects (editor): opacity scales the native line amount.`n" +
        "`thalf lineAmount = BlkLitNorm[0].x * gLineFX.z;`n" +
        "`t_pixelOut.a = max(_pixelOut.a, lineAmount) * gSpriteAlpha;`n" +
        "`t_pixelOut.rgb = lerp(_pixelOut.rgb, LineEffectColor(gLineColor, inWorldPos3D), lineAmount);`n`t`n" +
        $tail
    $s=$s.Replace("`r`n","`n")
    $count=([regex]::Matches($s,[regex]::Escape($old))).Count
    if($count -ne 1){throw "Expected one matching line blend, found $count."}
    return $s.Replace($old,$new)
}

$out=Join-Path (Split-Path -Parent $PSScriptRoot) 'build/line-shader'
New-Item -ItemType Directory -Force $out|Out-Null
$text=Get-Content -LiteralPath $Source -Raw
$base=Set-Registers $text $native
$unlitBase=Set-Registers $text $unlit
$variants=[ordered]@{
    lines=@((Add-LineEffects $base $litTail),'PaletteGradient');
    'lines-dual'=@((Add-LineEffects (Add-TwoTextureOverlay $base) $litTail),'PaletteGradient');
    'lines-nolight'=@((Add-LineEffects $unlitBase $unlitTail),'PaletteGradientNoLight');
    stock=@($base,'PaletteGradient');'stock-nolight'=@($unlitBase,'PaletteGradientNoLight')
}
foreach($name in $variants.Keys) {
    Set-Content -LiteralPath "$out/$name.hlsl" -Value $variants[$name][0]
    & $Fxc /nologo /T ps_3_0 /O3 /E $variants[$name][1] /Fo "$out/$name.bin" /Fc "$out/$name.asm" "$out/$name.hlsl"
    if($LASTEXITCODE){throw "Line shader compilation failed: $name"}
}
Get-ChildItem $out -Filter *.bin | Select-Object Name,Length
