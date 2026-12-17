#include "AI/AshenOathBossDecisionComponent.h"

#include "AbilitySystem/Ability/Boss/AshenOathBossSoulStarAbility.h"
#include "AbilitySystem/Data/Boss/AshenOathBossDashSwingActionData.h"
#include "AbilitySystem/AshenOathAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "Components/StateTreeComponent.h"
#include "Death/CombatDeathComponent.h"
#include "Game/AshenOathGameMode.h"
#include "GameplayTags/AshenOathGameplayTags.h"
#include "Kismet/GameplayStatics.h"
#include "Reaction/CombatHitReactionComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogAshenOathBossUtility, Log, All);

UAshenOathBossDecisionComponent::UAshenOathBossDecisionComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.bStartWithTickEnabled = false;

	SingleSwingUtility.PreferredDistance = 170.0f;
	SingleSwingUtility.CooldownSeconds = 0.75f;

	ComboUtility.PreferredDistance = 210.0f;
	ComboUtility.FacingWeight = 0.75f;
	ComboUtility.RecentUsePenalty = 1.0f;
	ComboUtility.CooldownSeconds = 2.5f;
	ComboUtility.PressureCost = 0.5f;

	ChargedSwingUtility.PreferredDistance = 260.0f;
	ChargedSwingUtility.FacingWeight = 0.9f;
	ChargedSwingUtility.RecentUsePenalty = 1.0f;
	ChargedSwingUtility.CooldownSeconds = 4.0f;
	ChargedSwingUtility.PressureCost = 0.5f;

	DashSwingUtility.PreferredDistance = 700.0f;
	DashSwingUtility.DistanceFalloff = 450.0f;
	DashSwingUtility.FacingWeight = 0.25f;
	DashSwingUtility.RecentUsePenalty = 1.0f;
	DashSwingUtility.CooldownSeconds = 5.0f;
	DashSwingUtility.PressureCost = 0.4f;
}

void UAshenOathBossDecisionComponent::InitializeDecisionStream(const int32 Seed)
{
	CombatDecisionRandomStream.Initialize(Seed);
	RecentAcceptedAttacks.Reset();
	PendingCombatDecision = {};
	Pressure = 0.0f;
	bNeedsBreather = false;
	for (float& LastAcceptedTime : LastAcceptedTimeSeconds)
	{
		LastAcceptedTime = -1.0f;
	}
}

void UAshenOathBossDecisionComponent::StartWatchingForSoulStar()
{
	AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	if (BossHealthChangedHandle.IsValid() || !Boss->SoulStarAbilitySpecHandle.IsValid())
	{
		return;
	}

	UAbilitySystemComponent* ASC = Boss->GetAbilitySystemComponent();
	BossHealthChangedHandle = ASC
		->GetGameplayAttributeValueChangeDelegate(UAshenOathAttributeSet::GetHealthAttribute())
		.AddUObject(this, &ThisClass::HandleBossHealthChanged);
	AbilityEndedHandle = ASC->OnAbilityEnded.AddUObject(this, &ThisClass::HandleSoulStarAbilityEnded);
}

void UAshenOathBossDecisionComponent::StopWatchingForSoulStar()
{
	AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	if (BossHealthChangedHandle.IsValid())
	{
		UAbilitySystemComponent* ASC = Boss->GetAbilitySystemComponent();
		ASC->GetGameplayAttributeValueChangeDelegate(UAshenOathAttributeSet::GetHealthAttribute())
			.Remove(BossHealthChangedHandle);
		ASC->OnAbilityEnded.Remove(AbilityEndedHandle);
		BossHealthChangedHandle.Reset();
		AbilityEndedHandle.Reset();
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(SoulStarTransitionTimer);
	}
	bAligningAfterSoulStar = false;
	ReleaseSoulStarTransitionProtection();
}

void UAshenOathBossDecisionComponent::HandleBossHealthChanged(const FOnAttributeChangeData& ChangeData)
{
	AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	UWorld* World = GetWorld();
	const AAshenOathGameMode* GameMode = World ? World->GetAuthGameMode<AAshenOathGameMode>() : nullptr;
	const float Threshold = Boss->GetAttributeSet()->GetMaxHealth() * SecondPhaseHealthFraction;
	if (bSoulStarTriggered || !GameMode || !GameMode->IsCombatActive() ||
		ChangeData.NewValue <= 0.0f || ChangeData.NewValue >= Threshold || ChangeData.OldValue < Threshold)
	{
		return;
	}

	bSoulStarTriggered = true;
	bSoulStarTransitionPending = true;
	SoulStarTransitionTimer = World->GetTimerManager().SetTimerForNextTick(this, &ThisClass::BeginSoulStarPhase);

	// DamageResolved follows the Health notification on the same hit. Protect the transition before it can stagger the Boss.
	Boss->GetAbilitySystemComponent()->AddLooseGameplayTag(AshenOathGameplayTags::State_Invulnerable);
}

void UAshenOathBossDecisionComponent::BeginSoulStarPhase()
{
	SoulStarTransitionTimer.Invalidate();
	AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	UWorld* World = GetWorld();
	const AAshenOathGameMode* GameMode = World ? World->GetAuthGameMode<AAshenOathGameMode>() : nullptr;
	if (!bSoulStarTransitionPending || !GameMode || !GameMode->IsCombatActive() || Boss->DeathComponent->IsDeathStarted())
	{
		ReleaseSoulStarTransitionProtection();
		return;
	}

	// Exit the old StateTree task before creating the ultimate's request. The old task can only cancel its own request.
	Boss->StateTreeComponent->StopLogic(TEXT("Boss Soul Star phase"));
	ClearPendingCombatDecision();
	Boss->CancelCombatAbilities();
	Boss->HitReactionComponent->ResetReaction();
	if (!bSoulStarTransitionPending)
	{
		return;
	}

	const FAshenOathBossAttackStartResult Result = Boss->RequestBossAttack(EAshenOathBossAttackType::SoulStar);
	ReleaseSoulStarTransitionProtection();
	if (Result.State != EAshenOathBossAttackStartState::Running)
	{
		if (Result.State != EAshenOathBossAttackStartState::Succeeded)
		{
			UE_LOG(LogAshenOathBossUtility, Warning, TEXT("Boss Soul Star could not start (%s)"), *GetNameSafe(Boss));
		}
		ScheduleCombatResume();
	}
}

void UAshenOathBossDecisionComponent::HandleSoulStarAbilityEnded(const FAbilityEndedData& EndedData)
{
	const AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	if (bSoulStarTriggered && EndedData.AbilitySpecHandle == Boss->SoulStarAbilitySpecHandle)
	{
		bAligningAfterSoulStar = !EndedData.bWasCancelled;
		ScheduleCombatResume(bAligningAfterSoulStar ? UAshenOathBossSoulStarAbility::LandingBlendOutSeconds : 0.0f);
	}
}

void UAshenOathBossDecisionComponent::ScheduleCombatResume(const float DelaySeconds)
{
	if (BossHealthChangedHandle.IsValid() && !SoulStarTransitionTimer.IsValid())
	{
		FTimerManager& TimerManager = GetWorld()->GetTimerManager();
		if (DelaySeconds > 0.0f)
		{
			TimerManager.SetTimer(SoulStarTransitionTimer, this, &ThisClass::ResumeCombat, DelaySeconds);
		}
		else
		{
			SoulStarTransitionTimer = TimerManager.SetTimerForNextTick(this, &ThisClass::ResumeCombat);
		}
	}
}

void UAshenOathBossDecisionComponent::ResumeCombat()
{
	SoulStarTransitionTimer.Invalidate();
	CastChecked<AAshenOathBossCharacter>(GetOwner())->StartCombatLogic();
}

void UAshenOathBossDecisionComponent::ReleaseSoulStarTransitionProtection()
{
	if (bSoulStarTransitionPending)
	{
		bSoulStarTransitionPending = false;
		CastChecked<AAshenOathBossCharacter>(GetOwner())->GetAbilitySystemComponent()->RemoveLooseGameplayTag(
			AshenOathGameplayTags::State_Invulnerable);
	}
}

void UAshenOathBossDecisionComponent::ReleasePressureWhileObserving(const float DeltaSeconds)
{
	Pressure = FMath::Max(0.0f, Pressure - PressureConfig.ReleasePerSecond * DeltaSeconds);
	if (bNeedsBreather && Pressure <= PressureConfig.ResumePressure)
	{
		bNeedsBreather = false;
		UE_LOG(LogAshenOathBossUtility, Verbose, TEXT("Breather finished Pressure=%.2f"), Pressure);
	}
}

bool UAshenOathBossDecisionComponent::ReconsiderCombatIntent()
{
	return ChooseFirstPhaseCombatIntent(UGameplayStatics::GetPlayerPawn(this, 0),
		LastMeleeRange, LastDashMinStartRange, LastDashMaxStartRange);
}

const FAshenOathBossAttackUtilityConfig& UAshenOathBossDecisionComponent::GetUtilityConfig(
	const EAshenOathBossAttackType AttackType) const
{
	switch (AttackType)
	{
	case EAshenOathBossAttackType::SingleSwing:
		return SingleSwingUtility;
	case EAshenOathBossAttackType::Combo:
		return ComboUtility;
	case EAshenOathBossAttackType::ChargedSwing:
		return ChargedSwingUtility;
	case EAshenOathBossAttackType::DashSwing:
		return DashSwingUtility;
	case EAshenOathBossAttackType::SoulStar:
	case EAshenOathBossAttackType::Count:
		break;
	}

	checkNoEntry();
	return SingleSwingUtility;
}

FAshenOathBossScoredAttack UAshenOathBossDecisionComponent::ScoreAttack(
	const FAshenOathBossCombatSnapshot& Snapshot,
	EAshenOathBossAttackType AttackType) const
{
	const FAshenOathBossAttackUtilityConfig& Config = GetUtilityConfig(AttackType);

	FAshenOathBossScoredAttack Result;
	Result.AttackType = AttackType;
	Result.BaseScore = Config.BaseScore;

	const float DistanceError =
		FMath::Abs(Snapshot.Distance2D - Config.PreferredDistance) /
		FMath::Max(1.0f, Config.DistanceFalloff);
	Result.DistancePenalty =
		Config.DistanceWeight * FMath::Clamp(DistanceError, 0.0f, 1.0f);

	Result.FacingPenalty =
		Config.FacingWeight *
		FMath::Clamp(Snapshot.FacingAngleDegrees / 180.0f, 0.0f, 1.0f);

	for (int32 Index = 0; Index < Snapshot.RecentAcceptedAttacks.Num(); ++Index)
	{
		if (Snapshot.RecentAcceptedAttacks[Index] == AttackType)
		{
			Result.RecentPenalty +=
				Config.RecentUsePenalty * (Index == 0 ? 1.0f : 0.5f);
		}
	}

	Result.TotalScore =
		Result.BaseScore -
		Result.DistancePenalty -
		Result.FacingPenalty -
		Result.RecentPenalty;
	return Result;
}

void UAshenOathBossDecisionComponent::BuildRankedAttacks(
	const FAshenOathBossCombatSnapshot& Snapshot,
	float MeleeRange,
	float DashMinStartRange,
	float DashMaxStartRange,
	TArray<FAshenOathBossScoredAttack, TInlineAllocator<AshenOathBossAttackCount>>& OutRanked)
{
	OutRanked.Reset();
	const AAshenOathBossCharacter* Boss =
		CastChecked<AAshenOathBossCharacter>(GetOwner());

	for (const EAshenOathBossAttackType AttackType : Snapshot.AvailableAttacks)
	{
		const bool bDash = AttackType == EAshenOathBossAttackType::DashSwing;
		if (bDash)
		{
			if (Snapshot.Distance2D <= DashMinStartRange ||
				Snapshot.Distance2D > DashMaxStartRange ||
				!IsValid(Boss->DashSwingAction) ||
				Snapshot.Distance2D <=
					Boss->DashSwingAction->StopDistance + KINDA_SMALL_NUMBER)
			{
				continue;
			}
		}
		else if (Snapshot.Distance2D > MeleeRange)
		{
			continue;
		}

		const int32 AttackIndex = static_cast<int32>(AttackType);
		check(AttackIndex >= 0 && AttackIndex < AshenOathBossAttackCount);

		const FAshenOathBossAttackUtilityConfig& Config =
			GetUtilityConfig(AttackType);
		const float LastAccepted =
			Snapshot.LastAcceptedTimeSeconds[AttackIndex];
		if (LastAccepted >= 0.0f &&
			Snapshot.WorldTimeSeconds - LastAccepted < Config.CooldownSeconds)
		{
			continue;
		}

		FAshenOathBossScoredAttack Scored = ScoreAttack(Snapshot, AttackType);
		Scored.TieBreak = CombatDecisionRandomStream.GetFraction();
		OutRanked.Add(Scored);

		UE_LOG(LogAshenOathBossUtility, Verbose,
			TEXT("Attack=%d Score=%.2f Base=%.2f Distance=%.2f Facing=%.2f Recent=%.2f"),
			AttackIndex, Scored.TotalScore, Scored.BaseScore,
			Scored.DistancePenalty, Scored.FacingPenalty,
			Scored.RecentPenalty);
	}

	OutRanked.Sort([](
		const FAshenOathBossScoredAttack& A,
		const FAshenOathBossScoredAttack& B)
	{
		if (A.TotalScore != B.TotalScore)
		{
			return A.TotalScore > B.TotalScore;
		}
		if (A.TieBreak != B.TieBreak)
		{
			return A.TieBreak > B.TieBreak;
		}
		return static_cast<uint8>(A.AttackType) <
			static_cast<uint8>(B.AttackType);
	});
}

void UAshenOathBossDecisionComponent::RecordAcceptedAttack(EAshenOathBossAttackType AttackType)
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const int32 AttackIndex = static_cast<int32>(AttackType);
	check(AttackIndex >= 0 && AttackIndex < AshenOathBossAttackCount);

	LastAcceptedTimeSeconds[AttackIndex] = World->GetTimeSeconds();
	Pressure = FMath::Min(1.0f, Pressure + GetUtilityConfig(AttackType).PressureCost);
	bNeedsBreather = bNeedsBreather || Pressure >= 1.0f;
	UE_LOG(LogAshenOathBossUtility, Verbose, TEXT("Accepted Attack=%d Pressure=%.2f NeedsBreather=%d"),
		AttackIndex, Pressure, bNeedsBreather);
	RecentAcceptedAttacks.Insert(AttackType, 0);
	if (RecentAcceptedAttacks.Num() > 2)
	{
		RecentAcceptedAttacks.SetNum(2);
	}
}

bool UAshenOathBossDecisionComponent::ChooseFirstPhaseCombatIntent(
	AActor* TargetActor,
	const float MeleeRange,
	const float DashMinStartRange,
	const float DashMaxStartRange)
{
	PendingCombatDecision = {};
	if (!FMath::IsFinite(MeleeRange) || !FMath::IsFinite(DashMinStartRange) ||
		!FMath::IsFinite(DashMaxStartRange) || MeleeRange < 0.0f ||
		DashMinStartRange < MeleeRange || DashMaxStartRange <= DashMinStartRange)
	{
		return false;
	}

	LastMeleeRange = MeleeRange;
	LastDashMinStartRange = DashMinStartRange;
	LastDashMaxStartRange = DashMaxStartRange;
	FAshenOathBossCombatSnapshot Snapshot;
	if (!CaptureFirstPhaseCombatSnapshot(TargetActor, Snapshot))
	{
		return false;
	}

	FAshenOathBossCombatDecision Decision;
	Decision.TargetActor = Snapshot.TargetActor;
	Decision.MeleeRange = MeleeRange;
	Decision.DashMinStartRange = DashMinStartRange;
	Decision.DashMaxStartRange = DashMaxStartRange;
	Decision.ApproachRange = MeleeRange;
	// Observe can turn at a limited speed before an attack or approach snaps to the target.
	bAligningAfterSoulStar = bAligningAfterSoulStar && Snapshot.FacingAngleDegrees > 1.0f;
	if (bNeedsBreather || bAligningAfterSoulStar)
	{
		Decision.Intent = EAshenOathBossCombatIntent::Wait;
	}
	else
	{
		BuildRankedAttacks(
			Snapshot, MeleeRange, DashMinStartRange, DashMaxStartRange, Decision.RankedAttacks);
		Decision.Intent = !Decision.RankedAttacks.IsEmpty()
			? EAshenOathBossCombatIntent::Attack
			: (Snapshot.Distance2D > MeleeRange ? EAshenOathBossCombatIntent::Approach : EAshenOathBossCombatIntent::Wait);
	}
	UE_LOG(LogAshenOathBossUtility, Verbose,
		TEXT("Intent=%d Distance=%.0f Pressure=%.2f NeedsBreather=%d Candidates=%d"),
		static_cast<int32>(Decision.Intent), Snapshot.Distance2D, Pressure, bNeedsBreather, Decision.RankedAttacks.Num());

	PendingCombatDecision = MoveTemp(Decision);
	return true;
}

bool UAshenOathBossDecisionComponent::CaptureFirstPhaseCombatSnapshot(
	AActor* TargetActor,
	FAshenOathBossCombatSnapshot& OutSnapshot) const
{
	OutSnapshot = {};
	const AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	if (Boss->IsActorBeingDestroyed() ||
		(Boss->DeathComponent && Boss->DeathComponent->IsDeathStarted()) ||
		!IsCurrentCombatTarget(TargetActor))
	{
		return false;
	}

	const UWorld* World = GetWorld();
	OutSnapshot.TargetActor = TargetActor;
	OutSnapshot.Distance2D = FVector::Dist2D(Boss->GetActorLocation(), TargetActor->GetActorLocation());
	if (!FMath::IsFinite(OutSnapshot.Distance2D))
	{
		OutSnapshot = {};
		return false;
	}

	const FVector ToTarget = (TargetActor->GetActorLocation() - Boss->GetActorLocation()).GetSafeNormal2D();
	if (!ToTarget.IsNearlyZero())
	{
		const float FacingDot = FVector::DotProduct(Boss->GetActorForwardVector().GetSafeNormal2D(), ToTarget);
		OutSnapshot.FacingAngleDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FacingDot, -1.0f, 1.0f)));
	}

	OutSnapshot.WorldTimeSeconds = World->GetTimeSeconds();
	OutSnapshot.RecentAcceptedAttacks = RecentAcceptedAttacks;
	for (int32 Index = 0; Index < AshenOathBossAttackCount; ++Index)
	{
		OutSnapshot.LastAcceptedTimeSeconds[Index] = LastAcceptedTimeSeconds[Index];
	}
	for (int32 Index = 0; Index < AshenOathBossAttackCount; ++Index)
	{
		const EAshenOathBossAttackType AttackType = static_cast<EAshenOathBossAttackType>(Index);
		FGameplayAbilitySpecHandle SpecHandle;
		if (AttackType != EAshenOathBossAttackType::SoulStar && Boss->CanStartBossAttack(AttackType, SpecHandle))
		{
			OutSnapshot.AvailableAttacks.Add(AttackType);
		}
	}
	return true;
}

bool UAshenOathBossDecisionComponent::IsCurrentCombatTarget(const AActor* TargetActor) const
{
	const AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	if (!IsValid(TargetActor) || !GetWorld() || TargetActor->GetWorld() != GetWorld() ||
		UGameplayStatics::GetPlayerPawn(Boss, 0) != TargetActor)
	{
		return false;
	}

	const UCombatDeathComponent* TargetDeath = TargetActor->FindComponentByClass<UCombatDeathComponent>();
	return !TargetDeath || !TargetDeath->IsDeathStarted();
}

bool UAshenOathBossDecisionComponent::IsAttackAllowed(const EAshenOathBossAttackType AttackType) const
{
	return AttackType == EAshenOathBossAttackType::SoulStar ? bSoulStarTransitionPending : !bSoulStarTransitionPending;
}

EAshenOathBossCombatIntent UAshenOathBossDecisionComponent::GetPendingCombatIntent()
{
	if (PendingCombatDecision.Intent != EAshenOathBossCombatIntent::None &&
		!IsCurrentCombatTarget(PendingCombatDecision.TargetActor.Get()))
	{
		PendingCombatDecision = {};
	}
	return PendingCombatDecision.Intent;
}

void UAshenOathBossDecisionComponent::ClearPendingCombatDecision()
{
	PendingCombatDecision = {};
}

bool UAshenOathBossDecisionComponent::TryConsumeApproachDecision(float& OutRange)
{
	if (PendingCombatDecision.Intent != EAshenOathBossCombatIntent::Approach)
	{
		return false;
	}

	if (!IsCurrentCombatTarget(PendingCombatDecision.TargetActor.Get()))
	{
		PendingCombatDecision = {};
		return false;
	}

	OutRange = PendingCombatDecision.ApproachRange;
	PendingCombatDecision = {};
	return true;
}

FAshenOathBossAttackStartResult UAshenOathBossDecisionComponent::RequestSelectedCombatAttack()
{
	if (PendingCombatDecision.Intent != EAshenOathBossCombatIntent::Attack)
	{
		return {};
	}

	const FAshenOathBossCombatDecision Decision = MoveTemp(PendingCombatDecision);
	PendingCombatDecision = {};
	if (!IsCurrentCombatTarget(Decision.TargetActor.Get()) || Decision.RankedAttacks.IsEmpty())
	{
		return {};
	}

	AAshenOathBossCharacter* Boss = CastChecked<AAshenOathBossCharacter>(GetOwner());
	auto SetFallback = [this, &Decision](const EAshenOathBossCombatIntent Intent)
	{
		// Activation may synchronously trigger a new StateTree decision. Do not
		// overwrite that decision with a fallback from this older request.
		if (PendingCombatDecision.Intent != EAshenOathBossCombatIntent::None ||
			!IsCurrentCombatTarget(Decision.TargetActor.Get()))
		{
			return;
		}

		PendingCombatDecision.TargetActor = Decision.TargetActor;
		PendingCombatDecision.Intent = Intent;
		PendingCombatDecision.ApproachRange = Decision.MeleeRange;
	};

	for (const FAshenOathBossScoredAttack& Candidate : Decision.RankedAttacks)
	{
		if (!IsCurrentCombatTarget(Decision.TargetActor.Get()))
		{
			return {};
		}

		const float CurrentDistance = FVector::Dist2D(
			Boss->GetActorLocation(), Decision.TargetActor->GetActorLocation());
		if (Candidate.AttackType == EAshenOathBossAttackType::DashSwing)
		{
			if (CurrentDistance <= Decision.DashMinStartRange ||
				CurrentDistance > Decision.DashMaxStartRange ||
				!IsValid(Boss->DashSwingAction) ||
				CurrentDistance <= Boss->DashSwingAction->StopDistance + KINDA_SMALL_NUMBER)
			{
				SetFallback(CurrentDistance > Decision.MeleeRange
					? EAshenOathBossCombatIntent::Approach
					: EAshenOathBossCombatIntent::Wait);
				return {};
			}
		}
		else if (CurrentDistance > Decision.MeleeRange)
		{
			SetFallback(EAshenOathBossCombatIntent::Approach);
			return {};
		}

		const FAshenOathBossAttackStartResult Result =
			Boss->RequestBossAttack(Candidate.AttackType);
		if (Result.State == EAshenOathBossAttackStartState::Rejected)
		{
			continue;
		}

		if (Result.State == EAshenOathBossAttackStartState::Running ||
			Result.State == EAshenOathBossAttackStartState::Succeeded)
		{
			RecordAcceptedAttack(Candidate.AttackType);
		}
		else
		{
			SetFallback(EAshenOathBossCombatIntent::Wait);
		}
		return Result;
	}

	SetFallback(FVector::Dist2D(Boss->GetActorLocation(), Decision.TargetActor->GetActorLocation()) > Decision.MeleeRange
		? EAshenOathBossCombatIntent::Approach : EAshenOathBossCombatIntent::Wait);
	return {};
}
