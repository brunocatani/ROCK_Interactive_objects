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
$nativeCollisionResolverPath = Join-Path $Root "src\runtime\NativeCollisionResolver.cpp"
$nativeRuntimeGuardPath = Join-Path $Root "src\runtime\NativeRuntimeGuard.cpp"
$motionAudioRuntimePath = Join-Path $Root "src\runtime\MotionAudioRuntime.cpp"
$nativeHookPath = Join-Path $Root "src\runtime\NativeOpenCloseHook.cpp"
$nativeSemanticRequestPath = Join-Path $Root "src\mechanism\NativeSemanticRequest.cpp"
$statePath = Join-Path $Root "src\mechanism\MechanismState.cpp"
$semanticPath = Join-Path $Root "src\mechanism\MechanismSemantics.cpp"
$catalogIndexPath = Join-Path $Root "src\mechanism\CatalogIndex.cpp"
$compatibilityPolicyPath = Join-Path $Root "src\mechanism\CompatibilityPolicy.cpp"
$compatibilityPackPath = Join-Path $Root "src\mechanism\CompatibilityPack.cpp"
$compatibilityLoaderPath = Join-Path $Root "src\runtime\CompatibilityLoader.cpp"
$serializationPath = Join-Path $Root "src\runtime\InteractiveObjectSerialization.cpp"
$serializationRegistrationPath = Join-Path $Root "src\runtime\Serialization.cpp"

$main = Get-Content -LiteralPath $mainPath -Raw
$cmake = Get-Content -LiteralPath $cmakePath -Raw
$exports = Get-Content -LiteralPath $exportsPath -Raw
$catalog = Get-Content -LiteralPath $catalogPath -Raw
$apiClient = Get-Content -LiteralPath $apiClientPath -Raw
$runtime = Get-Content -LiteralPath $runtimePath -Raw
$nativeCollisionResolver = Get-Content -LiteralPath $nativeCollisionResolverPath -Raw
$nativeRuntimeGuard = Get-Content -LiteralPath $nativeRuntimeGuardPath -Raw
$motionAudioRuntime = Get-Content -LiteralPath $motionAudioRuntimePath -Raw
$nativeHook = Get-Content -LiteralPath $nativeHookPath -Raw
$nativeSemanticRequest = Get-Content -LiteralPath $nativeSemanticRequestPath -Raw
$state = Get-Content -LiteralPath $statePath -Raw
$semantics = Get-Content -LiteralPath $semanticPath -Raw
$catalogIndex = Get-Content -LiteralPath $catalogIndexPath -Raw
$compatibilityPolicy = Get-Content -LiteralPath $compatibilityPolicyPath -Raw
$compatibilityPack = Get-Content -LiteralPath $compatibilityPackPath -Raw
$compatibilityLoader = Get-Content -LiteralPath $compatibilityLoaderPath -Raw
$serialization = Get-Content -LiteralPath $serializationPath -Raw
$serializationRegistration = Get-Content -LiteralPath $serializationRegistrationPath -Raw

Assert-Contains $main 'REL::Module::IsVR\(\)' "The plugin query must reject non-VR runtimes."
Assert-Contains $main 'const auto requiredRuntime = F4SE::RUNTIME_1_10_138;' "The query must use the canonical F4SEVR loader compatibility value."
Assert-Contains $main 'RuntimeVersion\(\)\s*<\s*requiredRuntime' "The query must enforce the F4SEVR minimum compatibility runtime."
Assert-Contains $main 'REL::Module::get\(\)\.version\(\)' "The query must read Fallout4VR.exe's actual file version through REL."
Assert-Contains $main 'executableVersion\s*!=\s*F4SE::RUNTIME_VR_1_2_72' "The query must enforce the exact supported Fallout4VR.exe file version."
Assert-NotContains $main 'RuntimeVersion\(\)[\s\S]{0,80}RUNTIME_LATEST_VR|RUNTIME_LATEST_VR[\s\S]{0,80}RuntimeVersion\(\)' "QueryInterface::RuntimeVersion must not use the executable-domain RUNTIME_LATEST_VR alias."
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
Assert-Contains $catalog "0x000F'4735" "The refrigerator definition must name its verified Fallout4.esm base form."
Assert-Contains $catalog "0x000B'D52E" "The file-cabinet policy must name verified Fallout4.esm base forms."
Assert-Contains $catalog 'makeEndpointSemanticProfile\(\)' "Every built-in mechanism must own an explicit semantic profile."

$mechanismFiles = Get-ChildItem -LiteralPath (Join-Path $Root "src\mechanism") -Recurse -File | Where-Object { $_.Extension -in @(".h", ".cpp") }
$mechanismText = ($mechanismFiles | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine
Assert-NotContains $mechanismText '\b(?:F4SE|REL|RE)::' "The mechanism foundation must remain independent of the engine and F4SE."
Assert-Contains $state 'authority_\s*==\s*MechanismAuthority::PlayerLatched' "Only the latched authority may drive scene-node transforms."
Assert-Contains $state 'qVelocity_\s*=\s*normalizedVelocity' "Mechanism state must preserve ROCK's authoritative coordinate velocity."
Assert-NotContains $state '\(clampedTarget\s*-\s*q_\)\s*/' "Mechanism state must not rederive velocity from frame deltas."
Assert-Contains $semantics 'rearmRadius' "Semantic detents must use a wider rearm band."
Assert-Contains $semantics 'stableSeconds\s*>=\s*profile\.settleSeconds' "Semantic completion must require a stable duration."
Assert-Contains $semantics 'stableSampleCount\s*>=\s*profile\.minimumSettleSamples' "Semantic completion must require consecutive stable observations."
Assert-Contains $semantics 'SemanticEventKind::NativeTakeover' "Native takeover must explicitly invalidate semantic state."
Assert-Contains $catalogIndex 'normalizedModelPathHash' "Catalogue candidates must be pre-indexed by normalized model path."
Assert-Contains $catalogIndex 'AmbiguousDefinition' "Ambiguous catalogue definitions must fail closed."
Assert-Contains $compatibilityPack 'kMaximumCompatibilityPackBytes' "Compatibility packs must enforce a hard file-size bound."
Assert-Contains $compatibilityPack 'DirectiveBeforeHeader' "Compatibility directives must remain behind a versioned pack header."
Assert-Contains $compatibilityPolicy 'ConflictingDirective' "Conflicting compatibility directives must fail closed."
Assert-Contains $compatibilityPolicy 'AmbiguousDefinition' "Compatibility inclusions must not create ambiguous instance ownership."

$productionSource = ((Get-ChildItem -LiteralPath (Join-Path $Root "src") -Recurse -File | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw }) -join [Environment]::NewLine) + [Environment]::NewLine + $cmake
Assert-NotContains $productionSource 'PAPER|ROCK_Immersive_Weapons' "Interactive Objects must not require another ROCK consumer."

Assert-Contains $cmake 'main_projects/ROCK/SDK/ROCK/include' "The addon must consume ROCK's central public SDK instead of a copied header."
Assert-Contains $apiClient 'ROCK_PROVIDER_API_V1_TOUCH_GRAB_TARGETS_TABLE_BYTES' "The client must require the complete V1 touch-grab table extent."
Assert-Contains $apiClient 'registerFrameCallbackForOwnerV1' "Runtime work must run through ROCK's owner-bound frame callback."
Assert-Contains $apiClient 'setTouchGrabTargetsForScopeV1' "The addon must publish touch targets through the scoped V1 API."
Assert-Contains $apiClient 'copyTouchGrabStatesForScopeV1' "The addon must consume provider-authoritative touch state."
Assert-Contains $apiClient 'requestTouchGrabYieldV1' "Native activation must be able to request deterministic ROCK yield."
Assert-Contains $runtime 'providerState\.coordinateVelocity' "Runtime semantics must consume ROCK's authoritative coordinate velocity."
Assert-Contains $runtime 'coordinateFinite' "Provider coordinates must be finite in addition to carrying the validity flag."
Assert-Contains $runtime '_compatibilityPolicy\.allows' "A model match must still pass built-in and compatibility instance policy."
Assert-Contains $runtime '_catalogIndex\.candidates' "Current-cell discovery must use the immutable catalogue index."
Assert-Contains $compatibilityLoader 'ROCK_Interactive_objects_' "Only namespaced compatibility-pack files may be loaded."
Assert-Contains $compatibilityLoader 'LookupForm\(' "Compatibility form selectors must resolve through the active load order."
Assert-Contains $compatibilityLoader 'installBuiltInFallback' "Malformed compatibility data must fall back to built-in exact policy."
Assert-Contains $runtime "kTesActivateEventSourceGetterRva\s*=\s*0x0042'A390" "Native activation takeover must use the verified Fallout4VR.exe 1.2.72 event-source getter."
Assert-Contains $runtime 'kTesActivateEventSourceGetterSignature' "The fixed FO4VR event-source getter must have an instruction-signature preflight."
Assert-Contains $runtime 'getTesActivateEventSourceFo4Vr\(\)' "Native activation takeover must register with the FO4VR engine activation event."
Assert-NotContains $runtime 'TESActivateEvent::GetEventSource\(\)' "The unmapped flat Address Library event-source getter must not be invoked in FO4VR."
Assert-Contains $runtime 'std::atomic<std::uint64_t>::is_always_lock_free' "Cross-thread native notifications must use a lock-free fixed-capacity target/action mailbox."
Assert-Contains $runtime 'consumePendingNativeRequests\(\)' "Native notifications must be consumed on ROCK's owner-frame path."
Assert-Contains $runtime '(?s)_pendingNativeRequestOverflow\.exchange.+_persisted\.clear\(\).+requestNativeTakeover' "Mailbox overflow must fail closed by invalidating persistence and yielding every tracked mechanism."
Assert-NotContains $runtime '_sessionActive' "ROCK's provider lifecycle must be the sole gameplay-readiness authority."
Assert-Contains $runtime 'ROCK touch-target lifecycle admitted' "The first usable provider frame must be observable in the runtime log."
Assert-Contains $runtime 'Mechanism scan cell=' "Every changed scan outcome must produce a bounded diagnostic summary."
Assert-Contains $runtime 'relevantMechanismModelPath\(modelPath\)' "Nearby refrigerator and file-cabinet models must be diagnosable even when unsupported."
Assert-Contains $nativeHook "0x0014'9840" "The hook must retain the verified Fallout4VR.exe 1.2.72 native dispatcher RVA."
Assert-Contains $nativeHook 'decodeDirectCallTarget\(address\)' "Every native dispatcher callsite must be validated before patching."
Assert-Contains $nativeHook 'trampoline\.write_call<5>' "The native dispatcher must be observed through its verified direct callsites."
Assert-Contains $nativeHook '(?s)queueNativeOpenCloseRequest\(.+?original\(reference, activator\)' "The hook must notify before preserving Bethesda's native dispatcher."
Assert-Contains $runtime 'REL::ID\(1480253\)' "Semantic requests must recheck the verified native open-state query."
Assert-Contains $runtime '(?s)_selfDispatchFormId\.\s*compare_exchange_strong.+?ActivateRef\(.+?1,\s*false,\s*false,\s*false\)' "Self-issued semantics must arm provenance before invoking the normal native activation path."
Assert-Contains $runtime '_selfDispatchActivationEventSeen\.load' "Self-issued activation must require the synchronous TESActivateEvent acknowledgement."
Assert-Contains $runtime 'acknowledgeSelfIssuedDispatcher\(' "Self-issued activation must require the later native dispatcher acknowledgement."
Assert-Contains $nativeSemanticRequest 'frame\s*>\s*state_\.authorityReadyFrame' "Self-issued activation must wait one owner frame after ROCK authority is gone."
Assert-Contains $nativeSemanticRequest 'DispatcherAcknowledgementTimedOut' "Self-issued activation acknowledgement must have a bounded fail-closed timeout."
Assert-Contains $motionAudioRuntime 'REL::ID\(160635\)' "Motion audio must use the verified descriptor-following playback path."
Assert-Contains $motionAudioRuntime 'REL::ID\(910376\)' "Descriptor resolution must use the verified VR listener distance instead of a guessed constant."
Assert-Contains $motionAudioRuntime 'using PlayFollowingDescriptor = void \(\*\)' "The verified playback helper has a void ABI; success must come from its output handle."
Assert-Contains $motionAudioRuntime 'REL::ID\(422259\)' "Motion audio volume must use the verified FO4VR sound-handle ABI."
Assert-Contains $motionAudioRuntime 'FadeOutAndRelease' "Motion audio handles must be released on stop and lifecycle cleanup."
Assert-Contains $motionAudioRuntime '(?s)door->loopSound.+door->openSound.+door->closeSound' "Door motion audio must prefer authored loop descriptors and preserve native one-shot fallbacks."
Assert-Contains $runtime '(?s)clearTrackedState\(\).+?stopAllMotionAudio' "Tracked-state teardown must release every live sound handle."
Assert-Contains $runtime '(?s)prepareNativeTakeover\(.+?stopMotionAudio' "Every native takeover must release motion-audio ownership."
Assert-Contains $runtime 'GetTESModel\(\)' "Curated mechanisms must be matched from the live reference model."
Assert-Contains $runtime 'GetObjectByName\(' "Curated mechanisms must resolve their verified moving node."
Assert-Contains $runtime 'native_physics::\s*resolveCollisionBody' "Published targets must resolve the exact collision body through the guarded FO4VR-native boundary."
Assert-NotContains $runtime 'IsbhkNPCollisionObject|spSystem->GetBodyId' "Scene scans must not dispatch virtually or call through unchecked collision-wrapper fields."
Assert-Contains $nativeCollisionResolver 'kCollisionObjectSceneObjectOffset\s*=\s*0x10' "The guarded resolver must validate collision-wrapper ownership."
Assert-Contains $nativeCollisionResolver 'kCollisionObjectPhysicsSystemOffset\s*=\s*0x20' "The guarded resolver must retain the verified FO4VR physics-system offset."
Assert-Contains $nativeCollisionResolver 'kCollisionObjectBodyIndexOffset\s*=\s*0x28' "The guarded resolver must retain the verified FO4VR body-index offset."
Assert-Contains $nativeCollisionResolver 'native_runtime::guardedCopy' "Native collision field reads must use the shared fail-closed memory boundary."
Assert-Contains $nativeRuntimeGuard '__try' "Native pointer reads and scene operations must fail closed across hardware exceptions."
Assert-Contains $nativeRuntimeGuard 'VirtualQuery' "Virtual scene dispatch must require an executable memory target."
Assert-Contains $runtime '(?s)readSceneObjectSnapshot.+?inspectVirtualDispatch.+?object->IsNode\(\)' "Scene traversal must validate IsNode dispatch before invoking it."
Assert-Contains $runtime '(?s)guardedInvoke\(\s*readSceneObjectSnapshot' "Every scene-object traversal step must remain inside the hardware-fault boundary."
Assert-Contains $runtime 'sceneReadFailureCount' "Scene traversal failures must be counted without unregistering ROCK's owner callback."
Assert-Contains $runtime 'sceneRead\(failures=' "Initial and bounded scan diagnostics must expose scene-read failures."
Assert-Contains $nativeCollisionResolver 'instanceWorld\s*!=\s*expectedHknpWorld' "Collision bodies must belong to the admitted ROCK frame's current hknpWorld."
Assert-Contains $runtime 'stage=collision-result' "Initial mechanism discovery must report the deepest collision-resolution stage."
Assert-Contains $runtime 'collisionObjectIdentity' "Tracked mechanisms must invalidate when rebuilt 3D reuses a body ID with a different collision object."
Assert-Contains $runtime 'lock->flags\s*&\s*kReferenceLockFlagLocked' "Locked references must remain native and physically immovable."
Assert-Contains $runtime 'GetByType<RE::ExtraTeleport>' "Load doors must never enter curated physical authority."
Assert-Contains $runtime '(?s)frameAllowsSceneWrites\(snapshot\).+applyLatchedPoses\(\)' "Scene writes must remain behind ROCK's lifecycle write gate."
Assert-Contains $runtime 'shouldApplyPlayerPose\(\)' "Scene writes must remain behind the latched-authority state gate."
Assert-Contains $runtime '(?s)ROCK gameplay writes blocked.+NativeTakeoverDisposition::\s*LifecycleSafety|NativeTakeoverDisposition::\s*LifecycleSafety.+ROCK gameplay writes blocked' "Menu/config blocking must use a reversible lifecycle-safety yield."
Assert-Contains $runtime '(?s)native open/close request.+NativeTakeoverDisposition::\s*ExternalAuthority|NativeTakeoverDisposition::\s*ExternalAuthority.+native open/close request' "Observed native requests must use destructive external-authority takeover."
Assert-Contains $runtime 'preservingLifecycleLatch' "Serialization must retain a lifecycle-safety latch while live authority is temporarily native."
Assert-Contains $runtime 'was superseded by external' "An external request must upgrade and invalidate an in-flight lifecycle yield."
Assert-Contains $runtime 'selfIssuedSupersedesLifecycle' "A self-issued native semantic action must invalidate a sibling mechanism's stale lifecycle latch."
Assert-Contains $serializationRegistration 'SetUniqueID' "The addon must own a stable F4SE serialization identity."
Assert-Contains $serializationRegistration 'SetSaveCallback' "Partial coordinates must register an F4SE save callback."
Assert-Contains $serializationRegistration 'SetLoadCallback' "Partial coordinates must register an F4SE load callback."
Assert-Contains $serializationRegistration 'SetRevertCallback' "Partial coordinates must clear on F4SE revert."
Assert-Contains $serialization 'ResolveFormID' "Serialized placed references must be remapped through F4SE."
Assert-Contains $serialization 'stableDefinitionKey' "Serialized state must bind to a stable mechanism-definition key."
Assert-Contains $serialization 'kMaximumPersistedMechanismStates' "Serialized state counts must remain bounded."

Assert-Contains $cmake 'BUILD_ROCK_INTERACTIVE_OBJECTS_TESTS' "The focused test preset must remain wired into CMake."
Assert-Contains $cmake 'POST_BUILD_COPY_PLUGIN' "The required auto-deploying build path must remain wired into CMake."
Assert-Contains $cmake 'ROCKInteractiveObjectsRuntimeSupport' "The guarded native collision resolver must be shared by production and focused tests."
Assert-Contains $cmake 'NativeRuntimeGuard\.cpp' "The shared native scene guard must be built into production and focused tests."

Write-Host "All ROCK Interactive Objects source regressions passed."
