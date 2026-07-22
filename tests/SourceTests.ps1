param(
    [Parameter(Mandatory = $true)]
    [string]$Root
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Assert-Contains {
    param(
        [string]$Text,
        [string]$Pattern,
        [string]$Failure
    )
    if ($Text -notmatch $Pattern) {
        throw $Failure
    }
}

function Assert-NotContains {
    param(
        [string]$Text,
        [string]$Pattern,
        [string]$Failure
    )
    if ($Text -match $Pattern) {
        throw $Failure
    }
}

$mainPath = Join-Path $Root "src\InteractiveObjectsMain.cpp"
$cmakePath = Join-Path $Root "CMakeLists.txt"
$exportsPath = Join-Path $Root "src\exports.def"
$catalogPath = Join-Path $Root "src\mechanism\CuratedCatalog.cpp"

$main = Get-Content -LiteralPath $mainPath -Raw
$cmake = Get-Content -LiteralPath $cmakePath -Raw
$exports = Get-Content -LiteralPath $exportsPath -Raw
$catalog = Get-Content -LiteralPath $catalogPath -Raw

Assert-Contains $main 'REL::Module::IsVR\(\)' "The plugin query must reject non-VR runtimes."
Assert-Contains $main 'const auto requiredRuntime = F4SE::RUNTIME_LATEST_VR;' "The query must define the F4SEVR minimum in the compatibility-version domain."
Assert-Contains $main 'RuntimeVersion\(\)\s*<\s*requiredRuntime' "The query must enforce the F4SEVR minimum compatibility runtime."
Assert-Contains $main 'REL::Module::get\(\)\.version\(\)' "The query must read Fallout4VR.exe's actual file version through REL."
Assert-Contains $main 'executableVersion\s*!=\s*F4SE::RUNTIME_VR_1_2_72' "The query must enforce the exact supported Fallout4VR.exe file version."
Assert-NotContains $main 'RuntimeVersion\(\)\s*(?:==|!=|<=|>=|<|>)\s*F4SE::RUNTIME_VR_1_2_72' "QueryInterface::RuntimeVersion must never be compared to the executable file-version constant."
Assert-Contains $main '(?s)F4SEPlugin_Query\(.+?\)\s+noexcept' "The query boundary must not propagate C++ exceptions."
Assert-Contains $main '(?s)F4SEPlugin_Load\(.+?\)\s+noexcept' "The load boundary must not propagate C++ exceptions."

Assert-Contains $exports '(?m)^\s*F4SEPlugin_Query\s*$' "The query entry point must be exported."
Assert-Contains $exports '(?m)^\s*F4SEPlugin_Load\s*$' "The load entry point must be exported."
Assert-NotContains $exports 'GetProviderApi' "The independent foundation must not expose a speculative provider API."

Assert-Contains $catalog 'PlayerHouse_KitchenRefrigeratorDoor02\.nif' "The approved refrigerator exterior-door definition is missing."
Assert-Contains $catalog 'PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh002' "The verified refrigerator moving node is missing."
Assert-Contains $catalog 'OfficeFileCabinet01\.nif' "The approved office file-cabinet definition is missing."
Assert-Contains $catalog 'B_DRAWER' "The verified file-cabinet drawer node is missing."

$mechanismFiles = Get-ChildItem -LiteralPath (Join-Path $Root "src\mechanism") -Recurse -File | Where-Object { $_.Extension -in @(".h", ".cpp") }
$mechanismText = ($mechanismFiles | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine
Assert-NotContains $mechanismText '\b(?:F4SE|REL|RE)::' "The mechanism foundation must remain independent of the engine and F4SE."

$productionSource = ((Get-ChildItem -LiteralPath (Join-Path $Root "src") -Recurse -File | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine) + [Environment]::NewLine + $cmake
Assert-NotContains $productionSource 'ROCKProviderApi|PAPERRedux|ROCK_Reanimate|ROCK_Immersive_Weapons' "This phase must not acquire an undeclared sibling or unfinished ROCK API dependency."

Assert-Contains $cmake 'BUILD_ROCK_INTERACTIVE_OBJECTS_TESTS' "The focused test preset must remain wired into CMake."
Assert-Contains $cmake 'POST_BUILD_COPY_PLUGIN' "The required auto-deploying build path must remain wired into CMake."

Write-Host "All ROCK Interactive Objects source regressions passed."
