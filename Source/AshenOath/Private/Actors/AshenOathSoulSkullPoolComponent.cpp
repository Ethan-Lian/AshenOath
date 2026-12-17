#include "Actors/AshenOathSoulSkullPoolComponent.h"

#include "AbilitySystem/Data/Boss/AshenOathBossSoulStarActionData.h"
#include "Actors/AshenOathSoulSkullProjectile.h"
#include "Actors/AshenOathSoulStar.h"
#include "Engine/World.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"

CSV_DECLARE_CATEGORY_EXTERN(SoulStar);

UAshenOathSoulSkullPoolComponent::UAshenOathSoulSkullPoolComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UAshenOathSoulSkullPoolComponent::InitializePool(const UAshenOathBossSoulStarActionData& Action)
{
	if (!Action.SkullClass || Action.SkullsPerBatch <= 0 || !(Action.SkullBatchIntervalSeconds > 0.0f) ||
		!(Action.SkullFlightDurationSeconds > 0.0f))
	{
		return;
	}

	// A batch can launch just before the oldest one lands. Leave one more batch for on-demand growth.
	const double Batches = FMath::CeilToDouble(double(Action.SkullFlightDurationSeconds) / Action.SkullBatchIntervalSeconds);
	if (!FMath::IsFinite(Batches) || Batches + 2 > MAX_int32 / Action.SkullsPerBatch)
	{
		return;
	}
	SkullClass = Action.SkullClass;
	WarmTarget = (int32(Batches) + 1) * Action.SkullsPerBatch;
	Capacity = WarmTarget + Action.SkullsPerBatch;
	SetComponentTickEnabled(true);
}

void UAshenOathSoulSkullPoolComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	TRACE_CPUPROFILER_EVENT_SCOPE(SoulPool_Prewarm);
	const double Start = FPlatformTime::Seconds();
	constexpr int32 PerFrame = 8;
	for (int32 Index = 0; Index < PerFrame && AllObjects.Num() < WarmTarget; ++Index)
	{
		AAshenOathSoulSkullProjectile* Skull = CreateSkull();
		if (!Skull)
		{
			SetComponentTickEnabled(false);
			break;
		}
		FreeList.Add(Skull);
	}

	const double ElapsedMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	WarmTotalMs += ElapsedMs;
	WarmMaxMs = FMath::Max(WarmMaxMs, ElapsedMs);
	++WarmFrames;
	if (AllObjects.Num() >= WarmTarget || !IsComponentTickEnabled())
	{
		SetComponentTickEnabled(false);
		UE_LOG(LogTemp, Display, TEXT("SoulPool Warm=%d Target=%d Cap=%d Frames=%d TotalMs=%.3f MaxMs=%.3f"),
			AllObjects.Num(), WarmTarget, Capacity, WarmFrames, WarmTotalMs, WarmMaxMs);
	}
}

AAshenOathSoulSkullProjectile* UAshenOathSoulSkullPoolComponent::CreateSkull()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulPool_SpawnActor);
	FActorSpawnParameters Params;
	Params.Owner = GetOwner();
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AAshenOathSoulSkullProjectile* Skull = GetWorld()->SpawnActor<AAshenOathSoulSkullProjectile>(
		SkullClass, GetOwner()->GetActorLocation(), FRotator::ZeroRotator, Params);
	if (!IsValid(Skull))
	{
		return nullptr;
	}
	// Blueprint construction can synchronously tear down the boss.
	if (!SkullClass)
	{
		Skull->Destroy();
		return nullptr;
	}

	Skull->SetActorTickEnabled(false);
	Skull->SetActorHiddenInGame(true);
	Skull->OnDestroyed.AddDynamic(this, &ThisClass::HandleDestroyed);
	AllObjects.Add(Skull);
	return Skull;
}

AAshenOathSoulSkullProjectile* UAshenOathSoulSkullPoolComponent::Acquire(AAshenOathSoulStar& Star)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulPool_Acquire);
	AAshenOathSoulSkullProjectile* Skull = nullptr;
	while (!FreeList.IsEmpty() && !Skull)
	{
		Skull = FreeList.Pop(EAllowShrinking::No).Get();
	}
	if (!Skull && AllObjects.Num() < Capacity)
	{
		Skull = CreateSkull();
		if (Skull)
		{
			++Growth;
			CSV_CUSTOM_STAT(SoulStar, PoolGrowth, 1, ECsvCustomStatOp::Accumulate);
		}
	}
	if (!Skull)
	{
		if (++Misses == 1)
		{
			UE_LOG(LogTemp, Warning, TEXT("SoulPool acquire failed at %d/%d"), AllObjects.Num(), Capacity);
		}
		CSV_CUSTOM_STAT(SoulStar, PoolMiss, 1, ECsvCustomStatOp::Accumulate);
		return nullptr;
	}
	if (Star.IsActorBeingDestroyed())
	{
		FreeList.Add(Skull);
		return nullptr;
	}
	Skull->ActiveStar = &Star;
	return Skull;
}

void UAshenOathSoulSkullPoolComponent::Release(AAshenOathSoulStar& Star, AAshenOathSoulSkullProjectile& Skull)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SoulPool_Release);
	if (Skull.ActiveStar != &Star || Skull.IsActorBeingDestroyed())
	{
		return;
	}
	Skull.ResetForPool();
	FreeList.Add(&Skull);
	CSV_CUSTOM_STAT(SoulStar, Returned, 1, ECsvCustomStatOp::Accumulate);
}

void UAshenOathSoulSkullPoolComponent::HandleDestroyed(AActor* Actor)
{
	// External destruction must not consume a slot or keep a draining star alive.
	AAshenOathSoulSkullProjectile* Skull = CastChecked<AAshenOathSoulSkullProjectile>(Actor);
	AllObjects.RemoveSingleSwap(Skull, EAllowShrinking::No);
	FreeList.RemoveSingleSwap(Skull, EAllowShrinking::No);
	if (AAshenOathSoulStar* Star = Skull->ActiveStar.Get())
	{
		Star->HandleSkullFinished(*Skull);
	}
}

void UAshenOathSoulSkullPoolComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	SetComponentTickEnabled(false);
	UE_LOG(LogTemp, Display, TEXT("SoulPool End Total=%d Free=%d Growth=%d Miss=%d"),
		AllObjects.Num(), FreeList.Num(), Growth, Misses);
	SkullClass = nullptr;
	Capacity = 0;
	FreeList.Reset();
	for (AAshenOathSoulSkullProjectile* Skull : AllObjects)
	{
		if (IsValid(Skull))
		{
			Skull->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleDestroyed);
			Skull->Destroy();
		}
	}
	AllObjects.Reset();
	Super::EndPlay(EndPlayReason);
}
