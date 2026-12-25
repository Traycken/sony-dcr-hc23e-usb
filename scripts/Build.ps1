[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release'
)

# CL is a reserved MSVC environment variable for compiler switches. On this
# machine it contains a compiler path, which makes MSBuild treat cl.exe itself
# as C++ source. Clear it only for this script/process.
Remove-Item Env:CL -ErrorAction SilentlyContinue

$repository = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build = Join-Path $repository 'build'
$visualStudio = 'C:\Program Files\Microsoft Visual Studio\2022\Community'

cmake -S $repository -B $build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_GENERATOR_INSTANCE=$visualStudio"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $build --config $Configuration
exit $LASTEXITCODE
