#include "Actors/AshenOathSoulStar.h"

#include "AbilitySystem/Data/Boss/AshenOathBossSoulStarActionData.h"
#include "Actors/AshenOathSoulSkullProjectile.h"
#include "Actors/AshenOathSoulSkullPoolComponent.h"
#include "CollisionQueryParams.h"
#include "Components/SceneComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/MiscTrace.h"

CSV_DEFINE_CATEGORY(SoulStar, true);

AAshenOathSoulStar::AAshenOathSoulStar()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

bool AAshenOathSoulStar::StartBombardment(
	const UAshenOathBossSoulStarActionData* ActionData,
	const FVector& InArenaCenter,
	AActor* InTarget)
{
	if (Phase != EPhase::Ready || !IsValid(ActionData) || !IsValid(GetOwner()) ||
		!IsValid(InTarget) || InArenaCenter.ContainsNaN() ||
		!ActionData->SkullClass || !ActionData->DamageEffect ||
		!FMath::IsFinite(ActionData->StarHeight) || ActionData->StarHeight <= 0.0f ||
		!FMath::IsFinite(ActionData->BombardmentDurationSeconds) || ActionData->BombardmentDurationSeconds <= 0.0f ||
		ActionData->SkullsPerBatch <= 0 ||
		!FMath::IsFinite(ActionData->SkullBatchIntervalSeconds) || ActionData->SkullBatchIntervalSeconds <= 0.0f ||
		!FMath::IsFinite(ActionData->SkullFlightDurationSeconds) || ActionData->SkullFlightDurationSeconds <= 0.0f ||
		!FMath::IsFinite(ActionData->ArenaRadius) || ActionData->ArenaRadius <= 0.0f ||
		!FMath::IsFinite(ActionData->PlayerBiasRadius) || ActionData->PlayerBiasRadius <= 0.0f ||
		!FMath::IsWithinInclusive(ActionData->PlayerBiasChance, 0.0f, 1.0f))
	{
		return false;
	}

	SkullPool = GetOwner()->FindComponentByClass<UAshenOathSoulSkullPoolComponent>();
	if (!SkullPool.IsValid())
	{
		return false;
	}

	ActiveActionData = ActionData;

	ArenaCenter = InArenaCenter;

	Target = InTarget;

	Phase = EPhase::Bombarding;

	TRACE_BOOKMARK(TEXT("SoulStar_Bombardment_Start"));

	FTimerManager& TimerManager = GetWorldTimerManager();
	FTimerManagerTimerParameters SpawnTimerParameters;
	SpawnTimerParameters.bLoop = true;
	SpawnTimerParameters.bMaxOncePerFrame = true;
	TimerManager.SetTimer(
		SpawnTimer, this, &ThisClass::SpawnSkullBatch, ActiveActionData->SkullBatchIntervalSeconds, SpawnTimerParameters);
	TimerManager.SetTimer(
		BombardmentTimer, this, &ThisClass::EndBombardment, ActiveActionData->BombardmentDurationSeconds, false);
	SetActorLocation(ArenaCenter + FVector(0.0, 0.0, ActiveActionData->StarHeight));
	return !IsActorBeingDestroyed();
}

void AAshenOathSoulStar::EndBombardment()
{
	GetWorldTimerManager().ClearTimer(SpawnTimer);
	Phase = EPhase::Draining;

	TRACE_BOOKMARK(TEXT("SoulStar_Bombardment_End"));

	OnBombardmentEnded();
	if (!IsActorBeingDestroyed() && ActiveSkulls.IsEmpty())
	{
		Destroy();
	}
}

void AAshenOathSoulStar::SpawnSkullBatch()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulStar_SpawnSkullBatch);
	CSV_SCOPED_TIMING_STAT(SoulStar, SpawnBatch);

	const int32 BatchSize = ActiveActionData->SkullsPerBatch;
	for (int32 SkullIndex = 0; SkullIndex < BatchSize && !IsActorBeingDestroyed(); ++SkullIndex)
	{
		SpawnSkull();
	}
	CSV_CUSTOM_STAT(SoulStar, ActiveAfterBatch, ActiveSkulls.Num(), ECsvCustomStatOp::Set);
}

void AAshenOathSoulStar::SpawnSkull()
{
	UAshenOathSoulSkullPoolComponent* Pool = SkullPool.Get();
	if (!Pool || !IsValid(GetOwner()))
	{
		return;
	}

	const AActor* TargetActor = Target.Get();
	const bool bSampleNearPlayer = TargetActor &&
		FVector::DistSquared2D(TargetActor->GetActorLocation(), ArenaCenter) <= FMath::Square(ActiveActionData->ArenaRadius) &&
		FMath::FRand() < ActiveActionData->PlayerBiasChance;
	const FVector SampleCenter = bSampleNearPlayer ? TargetActor->GetActorLocation() : ArenaCenter;
	const float SampleRadius = bSampleNearPlayer ? ActiveActionData->PlayerBiasRadius : ActiveActionData->ArenaRadius;

	FAshenOathSoulSkullLaunchParams LaunchParams;
	if (!TryPickImpactLocationInCircle(SampleCenter, SampleRadius, LaunchParams.ImpactLocation))
	{
		CSV_CUSTOM_STAT(SoulStar, SampleMiss, 1, ECsvCustomStatOp::Accumulate);
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(SoulStar_SpawnSkull);

	LaunchParams.DamageEffect = ActiveActionData->DamageEffect;
	LaunchParams.FlightDurationSeconds = ActiveActionData->SkullFlightDurationSeconds;

	LaunchParams.Origin = GetActorLocation();
	if (AAshenOathSoulSkullProjectile* Skull = Pool->Acquire(*this))
	{
		ActiveSkulls.Add(Skull);
		if (!Skull->Launch(LaunchParams))
		{
			HandleSkullFinished(*Skull);
		}
	}
}

bool AAshenOathSoulStar::TryPickImpactLocationInCircle(
	const FVector& SampleCenter,
	const float SampleRadius,
	FVector& OutImpactLocation) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulStar_PickImpactLocation);

	constexpr int32 MaxSampleAttempts = 8;
	constexpr double GroundTraceHalfHeight = 300.0;
	constexpr double MinimumGroundNormalZ = 0.7;
	const double ArenaRadiusSquared = FMath::Square(static_cast<double>(ActiveActionData->ArenaRadius));

	const UWorld* World = GetWorld();
	const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SoulRainGround), false, this);
	const FCollisionObjectQueryParams GroundObjects(ECC_WorldStatic);
	const FVector TraceHalfHeight(0.0, 0.0, GroundTraceHalfHeight);

	for (int32 AttemptIndex = 0; AttemptIndex < MaxSampleAttempts; ++AttemptIndex)
	{
		const FVector2D Offset = FMath::RandPointInCircle(SampleRadius);
		const FVector Sample(SampleCenter.X + Offset.X, SampleCenter.Y + Offset.Y, ArenaCenter.Z);
		if (FVector::DistSquared2D(Sample, ArenaCenter) > ArenaRadiusSquared)
		{
			continue;
		}

		FHitResult GroundHit;
		if (World->LineTraceSingleByObjectType(
			GroundHit, Sample + TraceHalfHeight, Sample - TraceHalfHeight, GroundObjects, QueryParams) &&
			GroundHit.ImpactNormal.Z >= MinimumGroundNormalZ)
		{
			OutImpactLocation = GroundHit.ImpactPoint;
			return true;
		}
	}

	return false;
}

void AAshenOathSoulStar::HandleSkullFinished(AAshenOathSoulSkullProjectile& Skull)
{
	if (!ActiveSkulls.RemoveSingleSwap(&Skull, EAllowShrinking::No))
	{
		return;
	}
	if (UAshenOathSoulSkullPoolComponent* Pool = SkullPool.Get())
	{
		Pool->Release(*this, Skull);
	}
	if (Phase == EPhase::Draining && ActiveSkulls.IsEmpty() && !IsActorBeingDestroyed())
	{
		Destroy();
	}
}

void AAshenOathSoulStar::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	FTimerManager& TimerManager = GetWorldTimerManager();
	TimerManager.ClearTimer(BombardmentTimer);
	TimerManager.ClearTimer(SpawnTimer);

	const TArray<TWeakObjectPtr<AAshenOathSoulSkullProjectile>> Skulls = MoveTemp(ActiveSkulls);
	if (UAshenOathSoulSkullPoolComponent* Pool = SkullPool.Get())
	{
		for (const TWeakObjectPtr<AAshenOathSoulSkullProjectile>& WeakSkull : Skulls)
		{
			if (AAshenOathSoulSkullProjectile* Skull = WeakSkull.Get())
			{
				Pool->Release(*this, *Skull);
			}
		}
	}

	Super::EndPlay(EndPlayReason);
}
