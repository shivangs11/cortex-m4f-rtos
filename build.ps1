# Windows alternative to the Makefile.
#   .\build.ps1          build the demo and tests
#   .\build.ps1 test     build, then run the tests in QEMU
#   .\build.ps1 run      build, then run the demo in QEMU
param([ValidateSet('build', 'test', 'run')] [string]$Target = 'build')

function Find-Tool($name, $pattern) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $hit = Get-ChildItem $pattern -ErrorAction SilentlyContinue | Select-Object -Last 1
    if ($hit) { return $hit.FullName }
    throw "$name not found"
}

Set-Location $PSScriptRoot
$gcc = Find-Tool 'arm-none-eabi-gcc' 'C:\Program Files\Arm\*\*\bin\arm-none-eabi-gcc.exe'
New-Item -ItemType Directory -Force build | Out-Null

$common = 'src/rtos.c', 'src/port_cm4f.c', 'bsp/startup.c', 'bsp/board.c'
$flags = '-mcpu=cortex-m4', '-mthumb', '-mfloat-abi=hard', '-mfpu=fpv4-sp-d16',
         '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra',
         '-ffunction-sections', '-fdata-sections', '-Iinclude', '-Isrc', '-Ibsp'
$link = '-T', 'bsp/mps2_an386.ld', '-nostartfiles', '--specs=nano.specs',
        '--specs=nosys.specs', '-Wl,--gc-sections'

foreach ($app in @(@('app/demo.c', 'build/demo.elf'), @('tests/test_main.c', 'build/test.elf'))) {
    & $gcc @flags $app[0] @common @link -o $app[1]
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "built $($app[1])"
}

if ($Target -ne 'build') {
    $qemu = Find-Tool 'qemu-system-arm' 'C:\Program Files\qemu\qemu-system-arm.exe'
    $elf = if ($Target -eq 'test') { 'build/test.elf' } else { 'build/demo.elf' }
    & $qemu -M mps2-an386 -nographic -semihosting -kernel $elf
    exit $LASTEXITCODE
}
