#include "Characters/AshenOathBossCharacter.h"

#include "AI/AshenOathBossDecisionComponent.h"
#include "AIController.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystem/Ability/Boss/AshenOathBossSingleSwingAbility.h"
#include "AbilitySystem/Ability/Boss/AshenOathBossComboAbility.h"
#include "AbilitySystem/Ability/Boss/AshenOathBossChargedSwingAbility.h"
#include "AbilitySystem/Ability/Boss/AshenOathBossDashSwingAbility.h"
#include "AbilitySystem/Ability/Boss/AshenOathBossSoulStarAbility.h"
#include "AbilitySystem/AshenOathAttributeSet.h"
#include "AbilitySystem/Data/AshenOathMeleeActionData.h"
#include "AbilitySystem/Data/Boss/AshenOathBossComboActionData.h"
#include "AbilitySystem/Data/Boss/AshenOathBossChargedSwingActionData.h"
#include "AbilitySystem/Data/Boss/AshenOathBossDashSwingActionData.h"
#include "AbilitySystem/Data/Boss/AshenOathBossSoulStarActionData.h"
#include "Actions/CombatMeleeComponent.h"
#include "Actors/AshenOathSoulSkullPoolComponent.h"
#include "Reaction/CombatHitReactionComponent.h"
#include "Death/CombatDeathComponent.h"
#include "Feedback/AshenOathCombatFeedbackComponent.h"
#include "Components/StateTreeComponent.h"
#include "Damage/CombatDamageComponent.h"
#include "Game/AshenOathGameMode.h"
#include "GameplayEffect.h"
#include "GameplayTags/AshenOathGameplayTags.h"
#include "GameFramework/CharacterMovementComponent.h"

AAshenOathBossCharacter::AAshenOathBossCharacter()
{
	AIControllerClass = AAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;

	AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystemComponent"));

	AbilitySystemComponent->SetIsReplicated(false);

	AttributeSet = CreateDefaultSubobject<UAshenOathAttributeSet>(TEXT("AttributeSet"));

	StateTreeComponent = CreateDefaultSubobject<UStateTreeComponent>(TEXT("StateTreeComponent"));
	DecisionComponent = CreateDefaultSubobject<UAshenOathBossDecisionComponent>(TEXT("DecisionComponent"));
	SoulSkullPool = CreateDefaultSubobject<UAshenOathSoulSkullPoolComponent>(TEXT("SoulSkullPool"));

	CombatDamageComponent = CreateDefaultSubobject<UCombatDamageComponent>(TEXT("CombatDamageComponent"));
	CombatDamageComponent->ConfigureInvulnerabilityTag(AshenOathGameplayTags::State_Invulnerable);
	CombatMeleeComponent = CreateDefaultSubobject<UCombatMeleeComponent>(TEXT("CombatMeleeComponent"));
	HitReactionComponent = CreateDefaultSubobject<UCombatHitReactionComponent>(
		TEXT("HitReactionComponent")
	);
	HitReactionComponent->ConfigureGameplayTags(
		AshenOathGameplayTags::State_Staggered,
		AshenOathGameplayTags::State_Dead,
		AshenOathGameplayTags::Ability_Action,
		AshenOathGameplayTags::State_Invulnerable
	);
	DeathComponent = CreateDefaultSubobject<UCombatDeathComponent>(TEXT("DeathComponent"));
	DeathComponent->ConfigureDeathContract(
		UAshenOathAttributeSet::GetHealthAttribute(),
		AshenOathGameplayTags::State_Dead
	);
	CombatFeedbackComponent = CreateDefaultSubobject<UAshenOathCombatFeedbackComponent>(
		TEXT("CombatFeedbackComponent")
	);

	SingleSwingAbilityClass = UAshenOathBossSingleSwingAbility::StaticClass();
	ComboAbilityClass = UAshenOathBossComboAbility::StaticClass();
	ChargedSwingAbilityClass = UAshenOathBossChargedSwingAbility::StaticClass();
	DashSwingAbilityClass = UAshenOathBossDashSwingAbility::StaticClass();
	SoulStarAbilityClass = UAshenOathBossSoulStarAbility::StaticClass();

	StateTreeComponent->SetStartLogicAutomatically(false);
}

void AAshenOathBossCharacter::BeginPlay()
{
	Super::BeginPlay();

	check(AbilitySystemComponent);
	check(AttributeSet);
	check(StateTreeComponent);
	check(DecisionComponent);
	DecisionComponent->InitializeDecisionStream(CombatDecisionSeed);

	AbilitySystemComponent->InitAbilityActorInfo(this, this);
	AbilityEndedDelegateHandle = AbilitySystemComponent->OnAbilityEnded.AddUObject(
		this,
		&AAshenOathBossCharacter::HandleAbilityEnded
	);
	DeathStartedHandle = DeathComponent->OnDeathStarted().AddUObject(
		this,
		&AAshenOathBossCharacter::HandleDeathStarted
	);
	DeathPresentationFinishedHandle = DeathComponent->OnDeathPresentationFinished().AddUObject(
		this, &AAshenOathBossCharacter::HandleDeathPresentationFinished
	);
	ApplyInitialAttributes();

	if (!bInitialAttributesApplied)
	{
		return;
	}

	CombatDamageComponent->ConfigureTerminalStateTag(AshenOathGameplayTags::State_Dead);

	DeathComponent->Initialize(AbilitySystemComponent);

	if (DeathComponent->IsDeathStarted())
	{
		return;
	}

	if (!GrantConfiguredAbilities())
	{
		return;
	}

	UWorld* World = GetWorld();

	AAshenOathGameMode* GameMode = World ? World->GetAuthGameMode<AAshenOathGameMode>() : nullptr;

	// Register the boss so GameMode can notify the UI system to build the corresponding boss UI.
	if (!IsValid(GameMode) || !GameMode->RegisterBoss(this))
	{
		return;
	}

	if (SoulStarAction)
	{
		SoulSkullPool->InitializePool(*SoulStarAction);
	}
}

void AAshenOathBossCharacter::StartCombatLogic()
{
	UWorld* World = GetWorld();
	AAshenOathGameMode* GameMode = World
		? World->GetAuthGameMode<AAshenOathGameMode>()
		: nullptr;

	if (!GameMode ||
		GameMode->GetActiveBoss() != this ||
		!GameMode->IsCombatActive() ||
		DeathComponent->IsDeathStarted() ||
		StateTreeComponent->IsRunning())
	{
		return;
	}

	DecisionComponent->StartWatchingForSoulStar();
	StateTreeComponent->StartLogic();
}

void AAshenOathBossCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	DecisionComponent->StopWatchingForSoulStar();
	DecisionComponent->ClearPendingCombatDecision();
	if (DeathComponent && DeathStartedHandle.IsValid())
	{
		DeathComponent->OnDeathStarted().Remove(DeathStartedHandle);
		DeathStartedHandle.Reset();
	}
	if (DeathComponent && DeathPresentationFinishedHandle.IsValid())
	{
		DeathComponent->OnDeathPresentationFinished().Remove(DeathPresentationFinishedHandle);
		DeathPresentationFinishedHandle.Reset();
	}

	if (StateTreeComponent)
	{
		StateTreeComponent->StopLogic(TEXT("Boss EndPlay"));
	}
	ClearPendingCombatDecision();

	CancelCombatAbilities();

	if (ActiveBossAttackRequest.IsValid())
	{
		FinishBossAttackRequest(true);
	}

	if (AbilitySystemComponent && AbilityEndedDelegateHandle.IsValid())
	{
		AbilitySystemComponent->OnAbilityEnded.Remove(AbilityEndedDelegateHandle);
		AbilityEndedDelegateHandle.Reset();
	}

	SingleSwingAbilitySpecHandle = FGameplayAbilitySpecHandle();
	ComboAbilitySpecHandle = FGameplayAbilitySpecHandle();
	ChargedSwingAbilitySpecHandle = FGameplayAbilitySpecHandle();
	DashSwingAbilitySpecHandle = FGameplayAbilitySpecHandle();
	SoulStarAbilitySpecHandle = FGameplayAbilitySpecHandle();
	SingleSwingEndedEvent.Clear();
	BossAttackEndedEvent.Clear();

	// unregister boss so the UI can remove the corresponding boss UI.
	if (UWorld* World = GetWorld())
	{
		if (AAshenOathGameMode* GameMode = World->GetAuthGameMode<AAshenOathGameMode>())
		{
			GameMode->UnregisterBoss(this);
		}
	}

	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->ClearActorInfo();
	}

	Super::EndPlay(EndPlayReason);
}

void AAshenOathBossCharacter::ApplyInitialAttributes()
{
	if (bInitialAttributesApplied || !InitialAttributesEffect)
	{
		return;
	}

	FGameplayEffectContextHandle EffectContext = AbilitySystemComponent->MakeEffectContext();
	EffectContext.AddSourceObject(this);

	const FGameplayEffectSpecHandle EffectSpec =
	    AbilitySystemComponent->MakeOutgoingSpec(InitialAttributesEffect, 1.0f, EffectContext);

	if (!EffectSpec.IsValid())
	{
		return;
	}

	const FActiveGameplayEffectHandle AppliedHandle =
	    AbilitySystemComponent->ApplyGameplayEffectSpecToSelf(*EffectSpec.Data.Get());

	if (AppliedHandle.WasSuccessfullyApplied())
	{
		bInitialAttributesApplied = true;
	}
}

UAbilitySystemComponent* AAshenOathBossCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystemComponent;
}

const UAshenOathAttributeSet* AAshenOathBossCharacter::GetAttributeSet() const
{
	return AttributeSet;
}

bool AAshenOathBossCharacter::RequestSingleSwing()
{
	return AbilitySystemComponent &&
		SingleSwingAbilitySpecHandle.IsValid() &&
		AbilitySystemComponent->TryActivateAbility(SingleSwingAbilitySpecHandle);
}

bool AAshenOathBossCharacter::IsSingleSwingActive() const
{
	const FGameplayAbilitySpec* Spec = AbilitySystemComponent && SingleSwingAbilitySpecHandle.IsValid()
		? AbilitySystemComponent->FindAbilitySpecFromHandle(SingleSwingAbilitySpecHandle)
		: nullptr;

	return Spec && Spec->IsActive();
}

void AAshenOathBossCharacter::CancelSingleSwing()
{
	if (AbilitySystemComponent && IsSingleSwingActive())
	{
		AbilitySystemComponent->CancelAbilityHandle(SingleSwingAbilitySpecHandle);
	}
}

bool AAshenOathBossCharacter::GrantConfiguredAbilities()
{
	if (!GrantAbilityIfNeeded(
		SingleSwingAbilityClass,
		SingleSwingAction,
		SingleSwingAbilitySpecHandle))
	{
		return false;
	}

	// Optional attack assets can be granted independently without changing the
	// existing single-swing startup contract.
	return (!ComboAction || GrantAbilityIfNeeded(
			ComboAbilityClass, ComboAction, ComboAbilitySpecHandle)) &&
		(!ChargedSwingAction || GrantAbilityIfNeeded(
			ChargedSwingAbilityClass, ChargedSwingAction, ChargedSwingAbilitySpecHandle)) &&
		(!DashSwingAction || GrantAbilityIfNeeded(
			DashSwingAbilityClass, DashSwingAction, DashSwingAbilitySpecHandle)) &&
		(!SoulStarAction || GrantAbilityIfNeeded(
			SoulStarAbilityClass, SoulStarAction, SoulStarAbilitySpecHandle));
}

bool AAshenOathBossCharacter::GrantAbilityIfNeeded(
	const TSubclassOf<UGameplayAbility> AbilityClass,
	UAshenOathActionData* ActionData,
	FGameplayAbilitySpecHandle& InOutHandle)
{
	if (InOutHandle.IsValid())
	{
		return true;
	}

	if (!AbilitySystemComponent || !AbilityClass || !IsValid(ActionData))
	{
		return false;
	}

	InOutHandle = AbilitySystemComponent->GiveAbility(
		FGameplayAbilitySpec(AbilityClass, 1, INDEX_NONE, ActionData)
	);
	return InOutHandle.IsValid();
}

void AAshenOathBossCharacter::CancelCombatAbilities()
{
	if (!AbilitySystemComponent)
	{
		return;
	}

	FGameplayTagContainer AbilityTags;
	AbilityTags.AddTag(AshenOathGameplayTags::Ability_Action);
	AbilitySystemComponent->CancelAbilities(&AbilityTags);
}

void AAshenOathBossCharacter::HandleAbilityEnded(const FAbilityEndedData& EndedData)
{
	const bool bOwnedRequestEnded =
		ActiveBossAttackRequest.IsValid() &&
		EndedData.AbilitySpecHandle == ActiveBossAttackSpec;

	if (bOwnedRequestEnded)
	{
		FinishBossAttackRequest(EndedData.bWasCancelled);
	}

	// Direct single-swing requests have their own completion observer.
	if (!bOwnedRequestEnded &&
		EndedData.AbilitySpecHandle == SingleSwingAbilitySpecHandle)
	{
		SingleSwingEndedEvent.Broadcast(EndedData.bWasCancelled);
	}
}

void AAshenOathBossCharacter::StopCombatForMatchEnd()
{
	CombatFeedbackComponent->StopCombatVocals();
	DecisionComponent->StopWatchingForSoulStar();
	DecisionComponent->ClearPendingCombatDecision();
	if (StateTreeComponent)
	{
		StateTreeComponent->StopLogic(TEXT("Match ended"));
	}
	ClearPendingCombatDecision();

	CancelCombatAbilities();

	if (ActiveBossAttackRequest.IsValid())
	{
		FinishBossAttackRequest(true);
	}

	if (CombatMeleeComponent)
	{
		CombatMeleeComponent->ResetCombatState();
	}

	if (HitReactionComponent)
	{
		HitReactionComponent->ResetReaction();
	}

	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
	}
}

void AAshenOathBossCharacter::HandleDeathStarted()
{
	StopCombatForMatchEnd();
	GetCharacterMovement()->DisableMovement();

	if (UWorld* World = GetWorld())
	{
		if (AAshenOathGameMode* GameMode =
			World->GetAuthGameMode<AAshenOathGameMode>())
		{
			GameMode->ReportBossDeath(this);
		}
	}
}

void AAshenOathBossCharacter::HandleDeathPresentationFinished()
{
	if (UWorld* World = GetWorld())
	{
		if (AAshenOathGameMode* GameMode = World->GetAuthGameMode<AAshenOathGameMode>())
		{
			GameMode->ReportDeathPresentationFinished(this);
		}
	}
}

FAshenOathBossAttackStartResult AAshenOathBossCharacter::RequestBossAttack(EAshenOathBossAttackType AttackType)
{
	FGameplayAbilitySpecHandle SpecHandle;
	if (!CanStartBossAttack(AttackType, SpecHandle))
	{
		return {};
	}

	const FAshenOathBossAttackRequestHandle Request =
		ReserveBossAttackRequest(SpecHandle);
	const bool bAccepted = AbilitySystemComponent->TryActivateAbility(SpecHandle);
	return ResolveBossAttackStart(Request, SpecHandle, bAccepted);
}

bool AAshenOathBossCharacter::CanStartBossAttack(
	const EAshenOathBossAttackType AttackType,
	FGameplayAbilitySpecHandle& OutSpecHandle) const
{
	if (!AbilitySystemComponent ||
			IsActorBeingDestroyed() ||
			bStartingBossAttack ||
			ActiveBossAttackRequest.IsValid() ||
			AbilitySystemComponent->HasMatchingGameplayTag(
				AshenOathGameplayTags::State_Dead) ||
			AbilitySystemComponent->HasMatchingGameplayTag(
				AshenOathGameplayTags::State_Staggered) ||
			!DecisionComponent->IsAttackAllowed(AttackType))
	{
		return false;
	}

	OutSpecHandle = ResolveBossAttackSpec(AttackType);

	const FGameplayAbilitySpec* Spec = OutSpecHandle.IsValid()
		? AbilitySystemComponent->FindAbilitySpecFromHandle(OutSpecHandle)
		: nullptr;

	return Spec && !Spec->IsActive();
}

FAshenOathBossAttackRequestHandle AAshenOathBossCharacter::ReserveBossAttackRequest(
	const FGameplayAbilitySpecHandle SpecHandle)
{
	// Zero is reserved for an invalid request handle.
	if (NextBossAttackRequestValue == 0)
	{
		++NextBossAttackRequestValue;
	}

	const FAshenOathBossAttackRequestHandle Request{
		NextBossAttackRequestValue++
	};

	// Record ownership before TryActivateAbility: activation or a Cost callback
	// may synchronously end the Ability.
	ActiveBossAttackRequest = Request;
	ActiveBossAttackSpec = SpecHandle;
	bStartingBossAttack = true;
	bSynchronousBossAttackEnded = false;
	bSynchronousBossAttackWasCancelled = false;
	bCancelBossAttackAfterStart = false;

	return Request;
}

FAshenOathBossAttackStartResult AAshenOathBossCharacter::ResolveBossAttackStart(
	const FAshenOathBossAttackRequestHandle Request,
	const FGameplayAbilitySpecHandle SpecHandle,
	const bool bAccepted)
{
	if (bCancelBossAttackAfterStart &&
		ActiveBossAttackRequest == Request)
	{
		const FGameplayAbilitySpec* RunningSpec =
			AbilitySystemComponent->FindAbilitySpecFromHandle(SpecHandle);

		if (RunningSpec && RunningSpec->IsActive())
		{
			AbilitySystemComponent->CancelAbilityHandle(SpecHandle);
		}

		if (ActiveBossAttackRequest == Request)
		{
			FinishBossAttackRequest(true);
		}
	}

	bStartingBossAttack = false;
	bCancelBossAttackAfterStart = false;

	if (bSynchronousBossAttackEnded)
	{
		return {
			bSynchronousBossAttackWasCancelled
				? EAshenOathBossAttackStartState::Failed
				: EAshenOathBossAttackStartState::Succeeded,
			Request
		};
	}

	if (!bAccepted)
	{
		ActiveBossAttackRequest = {};
		ActiveBossAttackSpec = {};
		return {};
	}

	const FGameplayAbilitySpec* RunningSpec =
		AbilitySystemComponent->FindAbilitySpecFromHandle(SpecHandle);

	if (!RunningSpec ||
		!RunningSpec->IsActive() ||
		!(ActiveBossAttackRequest == Request))
	{
		ActiveBossAttackRequest = {};
		ActiveBossAttackSpec = {};
		return {EAshenOathBossAttackStartState::Failed, Request};
	}

	return {EAshenOathBossAttackStartState::Running, Request};
}

bool AAshenOathBossCharacter::ChooseFirstPhaseCombatIntent(
	AActor* TargetActor,
	const float MeleeRange,
	const float DashMinStartRange,
	const float DashMaxStartRange)
{
	return DecisionComponent->ChooseFirstPhaseCombatIntent(
		TargetActor, MeleeRange, DashMinStartRange, DashMaxStartRange);
}

EAshenOathBossCombatIntent AAshenOathBossCharacter::GetPendingCombatIntent()
{
	return DecisionComponent->GetPendingCombatIntent();
}

bool AAshenOathBossCharacter::ReconsiderCombatIntent()
{
	return DecisionComponent->ReconsiderCombatIntent();
}

void AAshenOathBossCharacter::ClearPendingCombatDecision()
{
	DecisionComponent->ClearPendingCombatDecision();
}

bool AAshenOathBossCharacter::IsCurrentCombatTarget(const AActor* TargetActor) const
{
	return DecisionComponent->IsCurrentCombatTarget(TargetActor);
}

bool AAshenOathBossCharacter::TryConsumeApproachDecision(float& OutRange)
{
	return DecisionComponent->TryConsumeApproachDecision(OutRange);
}

FAshenOathBossAttackStartResult AAshenOathBossCharacter::RequestSelectedCombatAttack()
{
	return DecisionComponent->RequestSelectedCombatAttack();
}

bool AAshenOathBossCharacter::CancelBossAttack(FAshenOathBossAttackRequestHandle Request)
{
	if (!Request.IsValid() ||
		!(ActiveBossAttackRequest == Request) ||
		!AbilitySystemComponent)
	{
		return false;
	}

	if (bStartingBossAttack)
	{
		// Activation may not yet have made the spec active. Complete the
		// cancellation after TryActivateAbility returns.
		bCancelBossAttackAfterStart = true;
		return true;
	}

	const FGameplayAbilitySpec* Spec =
		AbilitySystemComponent->FindAbilitySpecFromHandle(
			ActiveBossAttackSpec
		);

	if (Spec && Spec->IsActive())
	{
		AbilitySystemComponent->CancelAbilityHandle(
			ActiveBossAttackSpec
		);
	}

	// OnAbilityEnded normally finishes the request synchronously. This
	// fallback covers an inactive spec that produced no end callback.
	if (ActiveBossAttackRequest == Request)
	{
		FinishBossAttackRequest(true);
	}

	return true;
}

FGameplayAbilitySpecHandle AAshenOathBossCharacter::ResolveBossAttackSpec(EAshenOathBossAttackType AttackType) const
{
	switch (AttackType)
	{
	case EAshenOathBossAttackType::SingleSwing:
		return SingleSwingAbilitySpecHandle;

	case EAshenOathBossAttackType::Combo:
		return ComboAbilitySpecHandle;

	case EAshenOathBossAttackType::ChargedSwing:
		return ChargedSwingAbilitySpecHandle;

	case EAshenOathBossAttackType::DashSwing:
		return DashSwingAbilitySpecHandle;

	case EAshenOathBossAttackType::SoulStar:
		return SoulStarAbilitySpecHandle;

	case EAshenOathBossAttackType::Count:
		break;
	}

	return FGameplayAbilitySpecHandle();
}

void AAshenOathBossCharacter::FinishBossAttackRequest(bool bWasCancelled)
{
	if (!ActiveBossAttackRequest.IsValid())
	{
		return;
	}

	const FAshenOathBossAttackRequestHandle FinishedRequest =
		ActiveBossAttackRequest;

	// Revoke ownership before notifying observers. A callback may immediately
	// request the next attack or make the StateTree exit this task.
	ActiveBossAttackRequest = {};
	ActiveBossAttackSpec = {};

	if (bStartingBossAttack)
	{
		bSynchronousBossAttackEnded = true;
		bSynchronousBossAttackWasCancelled = bWasCancelled;
		return;
	}

	BossAttackEndedEvent.Broadcast(FinishedRequest, bWasCancelled);
}
