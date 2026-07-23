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
$apiClientPath = Join-Path $Root "src\api\RockApiClient.cpp"
$runtimePath = Join-Path $Root "src\runtime\InteractiveObjectRuntime.cpp"
$nativeHookPath = Join-Path $Root "src\runtime\NativeOpenCloseHook.cpp"
$statePath = Join-Path $Root "src\mechanism\MechanismState.cpp"

$main = Get-Content -LiteralPath $mainPath -Raw
$cmake = Get-Content -LiteralPath $cmakePath -Raw
$exports = Get-Content -LiteralPath $exportsPath -Raw
$catalog = Get-Content -LiteralPath $catalogPath -Raw
$apiClient = Get-Content -LiteralPath $apiClientPath -Raw
$runtime = Get-Content -LiteralPath $runtimePath -Raw
$nativeHook = Get-Content -LiteralPath $nativeHookPath -Raw
$state = Get-Content -LiteralPath $statePath -Raw

Assert-Contains $main 'REL::Module::IsVR\(\)' "The plugin query must reject non-VR runtimes."
Assert-Contains $main 'const auto requiredRuntime = F4SE::RUNTIME_LATEST_VR;' "The query must define the F4SEVR minimum in the compatibility-version domain."
Assert-Contains $main 'RuntimeVersion\(\)\s*<\s*requiredRuntime' "The query must enforce the F4SEVR minimum compatibility runtime."
Assert-Contains $main 'REL::Module::get\(\)\.version\(\)' "The query must read Fallout4VR.exe's actual file version through REL."
Assert-Contains $main 'executableVersion\s*!=\s*F4SE::RUNTIME_VR_1_2_72' "The query must enforce the exact supported Fallout4VR.exe file version."
Assert-NotContains $main 'RuntimeVersion\(\)\s*(?:==|!=|<=|>=|<|>)\s*F4SE::RUNTIME_VR_1_2_72' "QueryInterface::RuntimeVersion must never be compared to the executable file-version constant."
Assert-Contains $main '(?s)F4SEPlugin_Query\(.+?\)\s+noexcept' "The query boundary must not propagate C++ exceptions."
Assert-Contains $main '(?s)F4SEPlugin_Load\(.+?\)\s+noexcept' "The load boundary must not propagate C++ exceptions."
Assert-Contains $main 'kGameLoaded' "The addon must connect to ROCK only after all F4SE plugins are loaded."
Assert-Contains $main 'kGameDataReady' "The addon must register engine event sinks after game data is ready."
Assert-Contains $main 'kPreLoadGame' "The addon must revoke touch targets before a save transition."
Assert-Contains $main 'kPostLoadGame' "The addon must rearm after a loaded save becomes live."
Assert-Contains $main 'kNewGame' "The addon must rearm for a new game."
Assert-Contains $main 'RegisterListener\(f4seMessageHandler\)' "The lifecycle message handler must be registered."

Assert-Contains $exports '(?m)^\s*F4SEPlugin_Query\s*$' "The query entry point must be exported."
Assert-Contains $exports '(?m)^\s*F4SEPlugin_Load\s*$' "The load entry point must be exported."
Assert-NotContains $exports 'GetProviderApi' "The independent foundation must not expose a speculative provider API."

Assert-Contains $catalog 'PlayerHouse_KitchenRefrigeratorDoor02\.nif' "The approved refrigerator exterior-door definition is missing."
Assert-Contains $catalog 'PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh002' "The verified refrigerator moving node is missing."
Assert-Contains $catalog 'PlayerHouse_Ruin_KitchenRefrigeratorDoor01\.nif' "The verified ruined refrigerator 01 definition is missing."
Assert-Contains $catalog 'PlayerHouse_Ruin_KitchenRefrigeratorDoor03\.nif' "The verified ruined refrigerator 03 definition is missing."
Assert-Contains $catalog 'PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003' "The verified ruined refrigerator moving node is missing."
Assert-Contains $catalog 'OfficeFileCabinet01\.nif' "The approved office file-cabinet definition is missing."
Assert-Contains $catalog 'OfficeFileCabinet02\.nif' "The verified office file-cabinet 02 definition is missing."
Assert-Contains $catalog 'OfficeFileCabinet03\.nif' "The verified office file-cabinet 03 definition is missing."
Assert-Contains $catalog 'B_DRAWER' "The verified file-cabinet drawer node is missing."

$mechanismFiles = Get-ChildItem -LiteralPath (Join-Path $Root "src\mechanism") -Recurse -File | Where-Object { $_.Extension -in @(".h", ".cpp") }
$mechanismText = ($mechanismFiles | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine
Assert-NotContains $mechanismText '\b(?:F4SE|REL|RE)::' "The mechanism foundation must remain independent of the engine and F4SE."
Assert-Contains $state 'authority_\s*==\s*MechanismAuthority::PlayerLatched' "Only the latched authority may drive scene-node transforms."

$productionSource = ((Get-ChildItem -LiteralPath (Join-Path $Root "src") -Recurse -File | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine) + [Environment]::NewLine + $cmake
Assert-NotContains $productionSource 'PAPERRedux|ROCK_Reanimate|ROCK_Immersive_Weapons' "Interactive Objects must not require another ROCK consumer."

Assert-Contains $cmake 'main_projects/ROCK/SDK/ROCK/include' "The addon must consume ROCK's central public SDK instead of a copied header."
Assert-Contains $apiClient 'ROCK_PROVIDER_API_V1_TOUCH_GRAB_TARGETS_TABLE_BYTES' "The client must require the complete V1 touch-grab table extent."
Assert-Contains $apiClient 'registerFrameCallbackForOwnerV1' "Runtime work must run through ROCK's owner-bound frame callback."
Assert-Contains $apiClient 'setTouchGrabTargetsForScopeV1' "The addon must publish touch targets through the scoped V1 API."
Assert-Contains $apiClient 'copyTouchGrabStatesForScopeV1' "The addon must consume provider-authoritative touch state."
Assert-Contains $apiClient 'requestTouchGrabYieldV1' "Native activation must be able to request deterministic ROCK yield."
Assert-Contains $runtime "kTesActivateEventSourceGetterRva\s*=\s*0x0042'A390" "Native activation takeover must use the verified Fallout4VR.exe 1.2.72 event-source getter."
Assert-Contains $runtime 'kTesActivateEventSourceGetterSignature' "The fixed FO4VR event-source getter must have an instruction-signature preflight."
Assert-Contains $runtime 'getTesActivateEventSourceFo4Vr\(\)' "Native activation takeover must register with the FO4VR engine activation event."
Assert-NotContains $runtime 'TESActivateEvent::GetEventSource\(\)' "The unmapped flat Address Library event-source getter must not be invoked in FO4VR."
Assert-Contains $runtime 'std::atomic<std::uint32_t>::is_always_lock_free' "Cross-thread native notifications must use a lock-free fixed-capacity mailbox."
Assert-Contains $runtime 'consumePendingNativeRequests\(\)' "Native notifications must be consumed on ROCK's owner-frame path."
Assert-NotContains $runtime '_sessionActive' "ROCK's provider lifecycle must be the sole gameplay-readiness authority."
Assert-Contains $runtime 'ROCK touch-target lifecycle admitted' "The first usable provider frame must be observable in the runtime log."
Assert-Contains $runtime 'Mechanism scan cell=' "Every changed scan outcome must produce a bounded diagnostic summary."
Assert-Contains $runtime 'relevantMechanismModelPath\(modelPath\)' "Nearby refrigerator and file-cabinet models must be diagnosable even when unsupported."
Assert-Contains $nativeHook "0x0014'9840" "The hook must retain the verified Fallout4VR.exe 1.2.72 native dispatcher RVA."
Assert-Contains $nativeHook 'decodeDirectCallTarget\(address\)' "Every native dispatcher callsite must be validated before patching."
Assert-Contains $nativeHook 'trampoline\.write_call<5>' "The native dispatcher must be observed through its verified direct callsites."
Assert-Contains $nativeHook '(?s)queueNativeOpenCloseRequest\(.+?original\(reference, activator\)' "The hook must notify before preserving Bethesda's native dispatcher."
Assert-Contains $runtime 'GetTESModel\(\)' "Curated mechanisms must be matched from the live reference model."
Assert-Contains $runtime 'GetObjectByName\(' "Curated mechanisms must resolve their verified moving node."
Assert-Contains $runtime 'spSystem->GetBodyId' "Published targets must name the exact collision body under the moving node."
Assert-Contains $runtime 'collisionObjectIdentity' "Tracked mechanisms must invalidate when rebuilt 3D reuses a body ID with a different collision object."
Assert-Contains $runtime 'lock->flags\s*&\s*kReferenceLockFlagLocked' "Locked references must remain native and physically immovable."
Assert-Contains $runtime 'GetByType<RE::ExtraTeleport>' "Load doors must never enter curated physical authority."
Assert-Contains $runtime '(?s)frameAllowsSceneWrites\(snapshot\).+applyLatchedPoses\(\)' "Scene writes must remain behind ROCK's lifecycle write gate."
Assert-Contains $runtime 'shouldApplyPlayerPose\(\)' "Scene writes must remain behind the latched-authority state gate."

Assert-Contains $cmake 'BUILD_ROCK_INTERACTIVE_OBJECTS_TESTS' "The focused test preset must remain wired into CMake."
Assert-Contains $cmake 'POST_BUILD_COPY_PLUGIN' "The required auto-deploying build path must remain wired into CMake."

Write-Host "All ROCK Interactive Objects source regressions passed."
