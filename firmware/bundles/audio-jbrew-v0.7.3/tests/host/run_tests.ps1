# Builds and runs the demo host simulation.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File run_tests.ps1 [-Gpp path\to\g++.exe]
#
# The harness compiles sim_demo.cpp against the real feature headers
# (features/demo under firmware/patternflow) and the stubs in stubs/.
# Default compiler is "g++" from PATH; w64devkit's g++.exe works too.
param(
  [string]$Gpp = "g++"
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$demo = Resolve-Path (Join-Path $here "..\..\..\..\patternflow\features\demo")
$work = Join-Path $env:TEMP "pf-demo-hostsim"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force -Path (Join-Path $work "features\demo") | Out-Null

foreach ($f in @("core_demo.h", "core_demo_http.h", "feature_demo.h", "demo_index.h")) {
  Copy-Item (Join-Path $demo $f) (Join-Path $work "features\demo") -Force
}
Copy-Item (Join-Path $here "stubs\*") $work -Recurse -Force
Copy-Item (Join-Path $here "sim_demo.cpp") $work -Force

Push-Location $work
try {
  & $Gpp -std=gnu++17 -O0 -g -Wall -Wextra -Wno-unused-parameter -I. -I features -o sim_demo.exe sim_demo.cpp
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  & .\sim_demo.exe
  exit $LASTEXITCODE
} finally {
  Pop-Location
}
