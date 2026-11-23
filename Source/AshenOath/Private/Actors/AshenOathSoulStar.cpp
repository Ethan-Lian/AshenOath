#include "Actors/AshenOathSoulStar.h"

#include "AbilitySystem/Data/Boss/AshenOathBossSoulStarActionData.h"
#include "Actors/AshenOathSoulSkullProjectile.h"
#include "CollisionQueryParams.h"
#include "Components/SceneComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameplayEffect.h"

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
		!FMath::IsFinite(ActionData->SkullsPerSecond) || ActionData->SkullsPerSecond <= 0.0f ||
		!FMath::IsFinite(ActionData->ArenaRadius) || ActionData->ArenaRadius <= 0.0f ||
		!FMath::IsFinite(ActionData->PlayerBiasRadius) || ActionData->PlayerBiasRadius <= 0.0f ||
		!FMath::IsWithinInclusive(ActionData->PlayerBiasChance, 0.0f, 1.0f) ||
		!FMath::IsFinite(ActionData->FinaleSafeRadius) || ActionData->FinaleSafeRadius < 0.0f)
	{
		return false;
	}

	ActiveActionData = ActionData;
	ArenaCenter = InArenaCenter;
	Target = InTarget;
	Phase = EPhase::Bombarding;

	FTimerManager& TimerManager = GetWorldTimerManager();
	const float SpawnInterval = 1.0f / ActiveActionData->SkullsPerSecond;
	TimerManager.SetTimer(SpawnTimer, this, &ThisClass::SpawnNextSkull, SpawnInterval, true);
	TimerManager.SetTimer(
		BombardmentTimer, this, &ThisClass::EndBombardment, ActiveActionData->BombardmentDurationSeconds, false);
	SetActorLocation(ArenaCenter + FVector(0.0, 0.0, ActiveActionData->StarHeight));
	return !IsActorBeingDestroyed();
}

bool AAshenOathSoulStar::IsInFinale() const
{
	return Phase == EPhase::ReleasingFinale || Phase == EPhase::Draining;
}

void AAshenOathSoulStar::EndBombardment()
{
	GetWorldTimerManager().ClearTimer(SpawnTimer);
	Phase = EPhase::ReleasingFinale;
	LaunchFinaleWave();
	if (IsActorBeingDestroyed())
	{
		return;
	}

	// Failed launches can destroy skulls synchronously while the batch is still being built.
	Phase = EPhase::Draining;
	OnFinaleBurst(FMath::Max(0, ActiveActionData->FinaleVisualSkullCount));
	if (!IsActorBeingDestroyed() && ActiveSkulls.IsEmpty())
	{
		Destroy();
	}
}

void AAshenOathSoulStar::LaunchFinaleWave()
{
	const AActor* TargetActor = Target.Get();
	if (!TargetActor)
	{
		return;
	}

	FAshenOathSoulSkullLaunchParams LaunchParams;
	LaunchParams.DamageEffect = ActiveActionData->DamageEffect;
	const FVector SafeCenter = TargetActor->GetActorLocation();
	const float ExclusionRadius = ActiveActionData->FinaleSafeRadius + LaunchParams.BlastRadius;
	const int32 ImpactSkullCount = ActiveActionData->FinaleImpactSkullCount;

	for (int32 Index = 0; Index < ImpactSkullCount && !IsActorBeingDestroyed(); ++Index)
	{
		if (TryPickImpactLocationInCircle(
			ArenaCenter, ActiveActionData->ArenaRadius, LaunchParams.ImpactLocation, SafeCenter, ExclusionRadius))
		{
			SpawnSkull(LaunchParams);
		}
	}
}

void AAshenOathSoulStar::SpawnNextSkull()
{
	const AActor* TargetActor = Target.Get();
	const bool bSampleNearPlayer = TargetActor && FMath::FRand() < ActiveActionData->PlayerBiasChance;
	const FVector SampleCenter = bSampleNearPlayer ? TargetActor->GetActorLocation() : ArenaCenter;
	const float SampleRadius = bSampleNearPlayer ? ActiveActionData->PlayerBiasRadius : ActiveActionData->ArenaRadius;

	FAshenOathSoulSkullLaunchParams LaunchParams;
	if (TryPickImpactLocationInCircle(SampleCenter, SampleRadius, LaunchParams.ImpactLocation))
	{
		LaunchParams.DamageEffect = ActiveActionData->DamageEffect;
		SpawnSkull(LaunchParams);
	}
}

void AAshenOathSoulStar::SpawnSkull(const FAshenOathSoulSkullLaunchParams& LaunchParams)
{
	AActor* Source = GetOwner();
	if (!IsValid(Source))
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = Source;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AAshenOathSoulSkullProjectile* Skull = GetWorld()->SpawnActor<AAshenOathSoulSkullProjectile>(
		ActiveActionData->SkullClass, GetActorLocation(), FRotator::ZeroRotator, SpawnParams);
	if (!IsValid(Skull))
	{
		return;
	}

	// Blueprint spawn callbacks can end the fight before SpawnActor returns.
	if (IsActorBeingDestroyed())
	{
		Skull->Destroy();
		return;
	}

	ActiveSkulls.Add(Skull);
	Skull->OnDestroyed.AddDynamic(this, &ThisClass::HandleSkullDestroyed);
	if (!Skull->Launch(LaunchParams))
	{
		Skull->Destroy();
	}
}

bool AAshenOathSoulStar::TryPickImpactLocationInCircle(
	const FVector& SampleCenter,
	const float SampleRadius,
	FVector& OutImpactLocation,
	const FVector& ExclusionCenter,
	const float ExclusionRadius) const
{
	constexpr int32 MaxSampleAttempts = 8;
	constexpr double GroundTraceHalfHeight = 300.0;
	constexpr double MinimumGroundNormalZ = 0.7;
	const double ArenaRadiusSquared = FMath::Square(static_cast<double>(ActiveActionData->ArenaRadius));
	const double ExclusionRadiusSquared = FMath::Square(static_cast<double>(ExclusionRadius));

	const UWorld* World = GetWorld();
	const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SoulRainGround), false, this);
	const FCollisionObjectQueryParams GroundObjects(ECC_WorldStatic);
	const FVector TraceHalfHeight(0.0, 0.0, GroundTraceHalfHeight);

	for (int32 AttemptIndex = 0; AttemptIndex < MaxSampleAttempts; ++AttemptIndex)
	{
		const FVector2D Offset = FMath::RandPointInCircle(SampleRadius);
		const FVector Sample(SampleCenter.X + Offset.X, SampleCenter.Y + Offset.Y, ArenaCenter.Z);
		if (FVector::DistSquared2D(Sample, ArenaCenter) > ArenaRadiusSquared ||
			(ExclusionRadius > 0.0f && FVector::DistSquared2D(Sample, ExclusionCenter) < ExclusionRadiusSquared))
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

void AAshenOathSoulStar::HandleSkullDestroyed(AActor* DestroyedActor)
{
	const TWeakObjectPtr<AAshenOathSoulSkullProjectile> Skull(Cast<AAshenOathSoulSkullProjectile>(DestroyedActor));
	if (ActiveSkulls.RemoveSingleSwap(Skull, EAllowShrinking::No) != 0 &&
		Phase == EPhase::Draining && ActiveSkulls.IsEmpty())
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
	for (const TWeakObjectPtr<AAshenOathSoulSkullProjectile>& WeakSkull : Skulls)
	{
		if (AAshenOathSoulSkullProjectile* Skull = WeakSkull.Get())
		{
			Skull->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleSkullDestroyed);
			Skull->Destroy();
		}
	}

	Super::EndPlay(EndPlayReason);
}
