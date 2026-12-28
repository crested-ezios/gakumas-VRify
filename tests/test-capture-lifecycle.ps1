#Requires -Version 7.0
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$project = Join-Path $root "build/vs2022/Plugin/$Configuration/GakuVRify.vcxproj"
if (!(Test-Path -LiteralPath $project)) { throw "Build the Plugin configuration first: $project" }
$definition = ([xml](Get-Content -LiteralPath $project -Raw)).Project.ItemDefinitionGroup.ClCompile
$includes = $definition.AdditionalIncludeDirectories.Split(';') |
    Where-Object { $_ -and $_ -notmatch '^%' } |
    ForEach-Object { '/I"{0}"' -f $_ }
. (Join-Path $root 'scripts/select-msvc.ps1')
$compiler = Get-VrifyToolchain -CompilerVersion ''
$folder = Join-Path $root 'build/hosted-plugin-tests'
$null = New-Item -ItemType Directory -Force -Path $folder
$name = 'capture-lifecycle'
$exe = Join-Path $folder "$name.exe"
$obj = Join-Path $folder "$name.obj"
$source = Join-Path $PSScriptRoot 'cpp/capture_lifecycle_tests.cpp'
$command = 'call "{0}" -arch=x64 -host_arch=x64 -vcvars_ver={1} && cl /nologo /EHsc /std:c++latest /utf-8 /MD /DGAKU_VRIFY_HOSTED=1 /DGAKUMAS_EXTERNAL_HOST=1 {2} /Fo"{3}" /Fe"{4}" "{5}" d3d11.lib user32.lib' -f $compiler.DeveloperCommand,$compiler.ToolsVersion,($includes -join ' '),$obj,$exe,$source
& $env:ComSpec /d /s /c $command
if ($LASTEXITCODE) { throw "Capture test compilation failed" }
& $exe
if ($LASTEXITCODE) { throw "Capture test failed" }
