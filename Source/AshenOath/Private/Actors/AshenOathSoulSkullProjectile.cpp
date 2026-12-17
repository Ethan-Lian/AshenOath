#include "Actors/AshenOathSoulSkullProjectile.h"

#include "Actors/AshenOathSoulStar.h"
#include "CollisionQueryParams.h"
#include "Components/DecalComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Damage/CombatDamageComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"

CSV_DECLARE_CATEGORY_EXTERN(SoulStar);

namespace
{
	constexpr double WarningLeadSeconds = 1.0;
	constexpr double DivePitchDegrees = -15.0;
	const FName FlightStreakTag(TEXT("SoulSkullFlightStreak"));
}

AAshenOathSoulSkullProjectile::AAshenOathSoulSkullProjectile()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));

	WarningDecal = CreateDefaultSubobject<UDecalComponent>(TEXT("WarningDecal"));
	WarningDecal->SetupAttachment(GetRootComponent());
	WarningDecal->SetAbsolute(true, true, true);
	WarningDecal->DecalSize = FVector::OneVector;
	WarningDecal->SetVisibility(false);
}

bool AAshenOathSoulSkullProjectile::Launch(const FAshenOathSoulSkullLaunchParams& Params)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_Launch);
	const UWorld* World = GetWorld();
	if (FlightState != EFlightState::Ready || !ActiveStar.IsValid() || !World || !IsValid(GetOwner()) || !Params.DamageEffect ||
		Params.ImpactLocation.ContainsNaN() ||
		!FMath::IsFinite(Params.FlightDurationSeconds) || Params.FlightDurationSeconds <= 0.0f ||
		!FMath::IsFinite(Params.BlastRadius) || Params.BlastRadius <= 0.0f)
	{
		return false;
	}

	StartLocation = Params.Origin;
	ImpactLocation = Params.ImpactLocation;
	LaunchTimeSeconds = World->GetTimeSeconds();
	FlightDurationSeconds = Params.FlightDurationSeconds;
	BlastRadius = Params.BlastRadius;
	DamageEffect = Params.DamageEffect;

	FlightState = EFlightState::Falling;

	// Use only the travel yaw so a steep descent still shows the skull's face.
	const FRotator TravelRotation = (ImpactLocation - StartLocation).Rotation();
	const double TravelYaw = TravelRotation.Yaw;
	SetActorLocationAndRotation(StartLocation, FRotator(DivePitchDegrees, TravelYaw, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
	SetActorHiddenInGame(false);
	if (UStaticMeshComponent* FlightStreak = FindComponentByTag<UStaticMeshComponent>(FlightStreakTag))
	{
		// The streak extends along local -X, independently of the skull's presentation pitch.
		FlightStreak->SetWorldRotation(TravelRotation);
	}

	if (FlightDurationSeconds <= WarningLeadSeconds)
	{
		ShowWarning(FlightDurationSeconds);
	}
	SetActorTickEnabled(true);
	CSV_CUSTOM_STAT(SoulStar, Launched, 1, ECsvCustomStatOp::Accumulate);
	if (FlightTrailEffect && GetNetMode() != NM_DedicatedServer)
	{
		FlightTrail = UNiagaraFunctionLibrary::SpawnSystemAttached(
			FlightTrailEffect, GetRootComponent(), NAME_None, FVector::ZeroVector, FRotator::ZeroRotator,
			EAttachLocation::KeepRelativeOffset, /*bAutoDestroy=*/true);
	}
	return true;
}

void AAshenOathSoulSkullProjectile::ResetForPool()
{
	ActiveStar.Reset();
	FlightState = EFlightState::Ready;
	SetActorTickEnabled(false);
	WarningDecal->SetVisibility(false);
	SetActorHiddenInGame(true);
	DamageEffect = nullptr;
	if (UNiagaraComponent* Trail = FlightTrail.Get())
	{
		Trail->DestroyComponent();
	}
	FlightTrail.Reset();
}

void AAshenOathSoulSkullProjectile::Tick(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_Tick);
	Super::Tick(DeltaSeconds);

	if (FlightState != EFlightState::Falling)
	{
		return;
	}

	const double ElapsedSeconds = GetWorld()->GetTimeSeconds() - LaunchTimeSeconds;
	const double Alpha = FMath::Clamp(ElapsedSeconds / FlightDurationSeconds, 0.0, 1.0);
	SetActorLocation(FMath::Lerp(StartLocation, ImpactLocation, Alpha));

	if (Alpha >= 1.0)
	{
		ResolveImpact();
	}
	else if (!WarningDecal->IsVisible() && FlightDurationSeconds - ElapsedSeconds <= WarningLeadSeconds)
	{
		ShowWarning(FlightDurationSeconds - ElapsedSeconds);
	}
}

void AAshenOathSoulSkullProjectile::ShowWarning(const float RemainingSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ShowWarning);
	// The decal projects along local X. Its Y and Z half extents define the ground footprint.
	constexpr double ProjectionHalfDepth = 30.0;
	WarningDecal->SetWorldTransform(FTransform(
		FRotator(-90.0, 0.0, 0.0),
		ImpactLocation,
		FVector(ProjectionHalfDepth, BlastRadius, BlastRadius)));
	// The material reads the fade-in as countdown progress. Its outer boundary is independent of that input.
	WarningDecal->SetFadeIn(0.0f, RemainingSeconds);
	WarningDecal->SetVisibility(true);
}

void AAshenOathSoulSkullProjectile::ResolveImpact()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ResolveImpact);
	CSV_SCOPED_TIMING_STAT(SoulStar, ResolveImpact);
	CSV_CUSTOM_STAT(SoulStar, Impacts, 1, ECsvCustomStatOp::Accumulate);

	// Applying damage can cancel the ability and return this skull before the call unwinds.
	const TWeakObjectPtr<AAshenOathSoulStar> ResolvingStar = ActiveStar;
	FlightState = EFlightState::Resolved;
	SetActorTickEnabled(false);
	WarningDecal->SetVisibility(false);
	if (ImpactEffect && GetNetMode() != NM_DedicatedServer)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ImpactVFX);
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(
			this, ImpactEffect, ImpactLocation, FRotator::ZeroRotator, FVector::OneVector, true, true,
			ENCPoolMethod::AutoRelease);
	}

	UWorld* World = GetWorld();
	AActor* SourceActor = GetOwner();
	if (IsValid(SourceActor))
	{
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SoulSkullImpact), false, this);
		QueryParams.AddIgnoredActor(SourceActor);

		TArray<FOverlapResult> Overlaps;

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ImpactOverlap);

			World->OverlapMultiByObjectType(
				Overlaps,
				ImpactLocation,
				FQuat::Identity,
				FCollisionObjectQueryParams(ECC_Pawn),
				FCollisionShape::MakeSphere(BlastRadius),
				QueryParams);
		}

		FCombatDamageAttempt Attempt;
		Attempt.SourceActor = SourceActor;
		Attempt.DamageEffect = DamageEffect;
		Attempt.HitTimeSeconds = World->GetTimeSeconds();
		Attempt.bRefreshActiveStagger = false;
		Attempt.bSuppressTargetHitEffect = true;

		TSet<AActor*> HitActors;
		for (const FOverlapResult& Overlap : Overlaps)
		{
			AActor* Target = Overlap.GetActor();
			if (!IsValid(Target) || HitActors.Contains(Target))
			{
				continue;
			}
			HitActors.Add(Target);

			if (UCombatDamageComponent* Damage = Target->FindComponentByClass<UCombatDamageComponent>())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ApplyDamage);
				Damage->ApplyDamageAttempt(Attempt);
				if (FlightState != EFlightState::Resolved || ActiveStar != ResolvingStar || IsActorBeingDestroyed())
				{
					return;
				}
			}
		}
	}

	if (AAshenOathSoulStar* Star = ResolvingStar.Get())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SoulSkull_ReturnOnImpact);
		Star->HandleSkullFinished(*this);
	}
}
