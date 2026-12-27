$ErrorActionPreference="Stop"
Set-Location "$PSScriptRoot\.."
$root = Join-Path $PWD "build_tmp\bench_profiles"
New-Item -ItemType Directory -Force $root | Out-Null
Copy-Item profiles\Profiles\silverpalace $root -Recurse -Force
$file=Join-Path $root "silverpalace\profile.json"
[IO.File]::WriteAllText($file, [IO.File]::ReadAllText($file).Replace("SilverPalaceClient-Win64-Shipping.exe","bench.exe"))
$env:CFX_PROFILE_ROOT=$root
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools/bench_hdr.cpp src/shaders_hlsl.cpp src/auto_exposure.cpp src/game_hdr.cpp src/profile.cpp src/json_lite.cpp src/logg.cpp -o build_tmp/bench.exe -ld3d11 -ldxgi -ldxguid
if ($LASTEXITCODE) { throw "Compilation failed" }
.\build_tmp\bench.exe | Tee-Object build_tmp/bench.log
if ($LASTEXITCODE) { throw "Hardware check failed $LASTEXITCODE" }
