#include "Actors/AshenOathSoulSkullProjectile.h"

#include "CollisionQueryParams.h"
#include "Components/DecalComponent.h"
#include "Components/SceneComponent.h"
#include "Damage/CombatDamageComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameplayEffect.h"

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
	const UWorld* World = GetWorld();
	if (FlightState != EFlightState::Ready || !World || !IsValid(GetOwner()) || !Params.DamageEffect ||
		Params.ImpactLocation.ContainsNaN() ||
		!FMath::IsFinite(Params.FlightDurationSeconds) || Params.FlightDurationSeconds <= 0.0f ||
		!FMath::IsFinite(Params.BlastRadius) || Params.BlastRadius <= 0.0f)
	{
		return false;
	}

	StartLocation = GetActorLocation();
	ImpactLocation = Params.ImpactLocation;
	LaunchTimeSeconds = World->GetTimeSeconds();
	FlightDurationSeconds = Params.FlightDurationSeconds;
	BlastRadius = Params.BlastRadius;
	DamageEffect = Params.DamageEffect;

	FlightState = EFlightState::Falling;
	ShowWarning();
	SetActorTickEnabled(true);
	return true;
}

void AAshenOathSoulSkullProjectile::Tick(float DeltaSeconds)
{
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
}

void AAshenOathSoulSkullProjectile::ShowWarning()
{
	// The decal projects along local X. Its Y and Z half extents define the ground footprint.
	constexpr double ProjectionHalfDepth = 30.0;
	WarningDecal->SetWorldTransform(FTransform(
		FRotator(-90.0, 0.0, 0.0),
		ImpactLocation,
		FVector(ProjectionHalfDepth, BlastRadius, BlastRadius)));
	WarningDecal->SetVisibility(true);
}

void AAshenOathSoulSkullProjectile::ResolveImpact()
{
	// Damage callbacks can synchronously end the fight and destroy this projectile.
	FlightState = EFlightState::Resolved;
	SetActorTickEnabled(false);
	WarningDecal->SetVisibility(false);

	UWorld* World = GetWorld();
	AActor* SourceActor = GetOwner();
	if (IsValid(SourceActor))
	{
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(SoulSkullImpact), false, this);
		QueryParams.AddIgnoredActor(SourceActor);

		TArray<FOverlapResult> Overlaps;
		World->OverlapMultiByObjectType(
			Overlaps,
			ImpactLocation,
			FQuat::Identity,
			FCollisionObjectQueryParams(ECC_Pawn),
			FCollisionShape::MakeSphere(BlastRadius),
			QueryParams);

		FCombatDamageAttempt Attempt;
		Attempt.SourceActor = SourceActor;
		Attempt.DamageEffect = DamageEffect;
		Attempt.HitTimeSeconds = World->GetTimeSeconds();
		Attempt.bRefreshActiveStagger = false;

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
				Damage->ApplyDamageAttempt(Attempt);
				if (IsActorBeingDestroyed())
				{
					return;
				}
			}
		}
	}

	Destroy();
}
