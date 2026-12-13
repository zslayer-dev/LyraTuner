#include "TunerWeaponValidate.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Materials/MaterialInstanceConstant.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"
#include "TunerCombatProfile.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponPlan.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerWeaponValidate, Log, All);

namespace LyraTunerWeaponValidateImpl
{
	/** float 프로퍼티를 double로 읽을 때의 오차를 흡수하는 허용치(Create와 같음). */
	constexpr double ValueTolerance = 1e-6;

	/** 색 비교 허용치(선형 값, sRGB 8비트 왕복 오차 흡수, Create와 같음). */
	constexpr float TintTolerance = 1e-3f;

	FString Fail(const FString& Text)
	{
		return TEXT("FAIL ") + Text;
	}

	/** 규칙 결과를 만든다. 근거 중 "FAIL "이 하나라도 있으면 실패. */
	FTunerWeaponRuleResult MakeRule(int32 Rule, const TCHAR* Name, TArray<FString>&& Evidence)
	{
		FTunerWeaponRuleResult R;
		R.Rule = Rule;
		R.Name = Name;
		R.bPassed = !Evidence.ContainsByPredicate([](const FString& E) { return E.StartsWith(TEXT("FAIL ")); });
		R.Evidence = MoveTemp(Evidence);
		return R;
	}

	const FTunerWeaponGraphNode* FindNode(const FTunerWeaponGraph& Graph, FName Role)
	{
		return Graph.Nodes.FindByPredicate([Role](const FTunerWeaponGraphNode& N) { return N.Role == Role; });
	}

	bool IsUsable(const FTunerWeaponGraphNode* Node)
	{
		return Node && Node->bDestExists && Node->bDestLoaded;
	}

	FString ShortName(const FString& PackageName)
	{
		return FPackageName::GetShortName(PackageName);
	}

	FString BuildMarkdown(const FTunerWeaponValidation& V)
	{
		FString Md = FString::Printf(TEXT("## 무기 검증: %s (기반 %s) - %s\n\n| 규칙 | 결과 |\n|---|---|\n"),
			*V.WeaponId, *V.BaseWeapon.ToString(), V.bPassed ? TEXT("통과") : TEXT("실패"));
		for (const FTunerWeaponRuleResult& R : V.Rules)
		{
			Md += FString::Printf(TEXT("| (%d) %s | %s |\n"), R.Rule, *R.Name, R.bPassed ? TEXT("통과") : TEXT("**실패**"));
		}
		for (const FTunerWeaponRuleResult& R : V.Rules)
		{
			Md += FString::Printf(TEXT("\n### (%d) %s - %s\n"), R.Rule, *R.Name, R.bPassed ? TEXT("통과") : TEXT("실패"));
			for (const FString& E : R.Evidence)
			{
				Md += FString::Printf(TEXT("- %s\n"), *E);
			}
		}
		return Md;
	}

	/**
	 * PropertyPath 한 단계를 따라간다. 배열 원소 객체(예: Fragments의 각 조각)에 프로퍼티가 없으면 건너뛴다(bOptional).
	 * 마지막 단계 값은 객체·클래스 참조여야 하고, 가리키는 패키지 이름을 Out에 모은다.
	 */
	void WalkPath(const void* Container, const UStruct* Type, const TArray<FString>& Segments, int32 Index, bool bOptional,
		TArray<FString>& Out, FString& Error)
	{
		FString Name = Segments[Index];
		const bool bAll = Name.EndsWith(TEXT("[*]"));
		if (bAll)
		{
			Name.LeftChopInline(3);
		}
		const FProperty* Property = FindFProperty<FProperty>(Type, FName(*Name));
		if (!Property)
		{
			if (!bOptional && Error.IsEmpty())
			{
				Error = FString::Printf(TEXT("property %s not found on %s"), *Name, *Type->GetName());
			}
			return;
		}

		TArray<const void*> Values;
		const FProperty* ValueProperty = Property;
		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Container);
		if (bAll)
		{
			const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
			if (!ArrayProperty)
			{
				Error = FString::Printf(TEXT("property %s is not an array"), *Name);
				return;
			}
			FScriptArrayHelper Helper(ArrayProperty, ValuePtr);
			for (int32 i = 0; i < Helper.Num(); ++i)
			{
				Values.Add(Helper.GetRawPtr(i));
			}
			ValueProperty = ArrayProperty->Inner;
		}
		else
		{
			Values.Add(ValuePtr);
		}

		const bool bLast = Index == Segments.Num() - 1;
		for (const void* Value : Values)
		{
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(ValueProperty))
			{
				UObject* Object = ObjectProperty->GetObjectPropertyValue(Value);
				if (!Object)
				{
					continue;
				}
				if (bLast)
				{
					Out.AddUnique(Object->GetPackage()->GetName());
				}
				else
				{
					WalkPath(Object, Object->GetClass(), Segments, Index + 1, /*bOptional*/ bAll, Out, Error);
				}
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(ValueProperty); StructProperty && !bLast)
			{
				WalkPath(Value, StructProperty->Struct, Segments, Index + 1, /*bOptional*/ false, Out, Error);
			}
			else
			{
				Error = FString::Printf(TEXT("property %s has unsupported type %s"), *Name, *ValueProperty->GetClass()->GetName());
				return;
			}
		}
	}

	/** 사본의 대표 에셋을 로드한다. */
	UObject* LoadMainAsset(const FString& PackageName)
	{
		const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetShortName(PackageName);
		return LoadObject<UObject>(nullptr, ObjectPath, {}, LOAD_NoWarn);
	}

	/**
	 * 특수 링크(PropertyPath가 '@'로 시작, S6.5). 리플렉션으로 안 보이는 외형 참조를 읽는다.
	 * "@SkeletalMeshTemplates": BP 계층의 SkeletalMeshComponent 템플릿(SCS + 상속 오버라이드)이 가리키는 메시.
	 * "@Materials": 스켈레탈 메시의 GetMaterials() 머티리얼.
	 */
	void ReadSpecialLink(UObject* Asset, const FString& Path, TArray<FString>& Out, FString& Error)
	{
		auto AddPackage = [&Out](const UObject* Object)
		{
			if (Object)
			{
				Out.AddUnique(Object->GetPackage()->GetName());
			}
		};
		if (Path == TEXT("@SkeletalMeshTemplates"))
		{
			const UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
			if (!Blueprint || !Blueprint->GeneratedClass)
			{
				Error = TEXT("not a blueprint");
				return;
			}
			for (UClass* Class = Blueprint->GeneratedClass; Class; Class = Class->GetSuperClass())
			{
				const UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(Class);
				if (!BPGC)
				{
					break;
				}
				TArray<UActorComponent*> Templates;
				if (BPGC->SimpleConstructionScript)
				{
					for (const USCS_Node* Node : BPGC->SimpleConstructionScript->GetAllNodes())
					{
						if (Node && Node->ComponentTemplate)
						{
							Templates.Add(Node->ComponentTemplate);
						}
					}
				}
				if (BPGC->InheritableComponentHandler)
				{
					BPGC->InheritableComponentHandler->GetAllTemplates(Templates);
				}
				for (const UActorComponent* Template : Templates)
				{
					if (const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Template))
					{
						AddPackage(Mesh->GetSkeletalMeshAsset());
					}
				}
			}
			return;
		}
		if (Path == TEXT("@Materials"))
		{
			const USkeletalMesh* Mesh = Cast<USkeletalMesh>(Asset);
			if (!Mesh)
			{
				Error = TEXT("not a skeletal mesh");
				return;
			}
			for (const FSkeletalMaterial& Material : Mesh->GetMaterials())
			{
				AddPackage(Material.MaterialInterface);
			}
			return;
		}
		Error = FString::Printf(TEXT("unknown special link %s"), *Path);
	}

	/** 링크를 읽을 객체: BP면 생성 클래스 CDO(실효값), 아니면 에셋 자신. */
	UObject* LinkContainer(UObject* Asset)
	{
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
		{
			return Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
		}
		return Asset;
	}
}

FTunerWeaponValidation LyraTuner::Weapon::ValidateWeaponGraph(const FTunerWeaponGraph& Graph, const FTunerWeaponCopyTable& Table)
{
	using namespace LyraTunerWeaponValidateImpl;

	FTunerWeaponValidation V;
	V.WeaponId = Graph.WeaponId;
	V.BaseWeapon = Graph.BaseWeapon;

	// 이 무기의 복제 세트: 수치 사슬 + (외형 사본이 있으면) 외형 사슬(S6.5).
	TArray<FTunerWeaponCopySource> Copies = Table.Copies;
	TArray<FTunerWeaponChainLink> Chain = Table.Chain;
	if (Graph.bHasAppearance)
	{
		Copies.Append(Table.AppearanceCopies);
		Chain.Append(Table.AppearanceChain);
	}
	if (Graph.bHasCombat)
	{
		Copies.Append(Table.CombatCopies);
	}
	TSet<FString> Sources;
	for (const FTunerWeaponCopySource& Copy : Copies)
	{
		Sources.Add(Copy.SourcePackage);
	}

	// (1) 사본 존재·로드
	{
		TArray<FString> E;
		int32 Ok = 0;
		for (const FTunerWeaponCopySource& Copy : Copies)
		{
			const FTunerWeaponGraphNode* Node = FindNode(Graph, Copy.Role);
			if (!Node || !Node->bDestExists)
			{
				E.Add(Fail(FString::Printf(TEXT("%s: copy missing %s"), *Copy.Role.ToString(), Node ? *Node->DestPackage : TEXT("(no node)"))));
			}
			else if (!Node->bDestLoaded)
			{
				E.Add(Fail(FString::Printf(TEXT("%s: copy failed to load %s"), *Copy.Role.ToString(), *Node->DestPackage)));
			}
			else
			{
				++Ok;
			}
		}
		E.Insert(FString::Printf(TEXT("%d/%d copies exist and load"), Ok, Copies.Num()), 0);
		if (!Graph.bHasAppearance && !Table.AppearanceCopies.IsEmpty())
		{
			E.Add(TEXT("appearance: shared with base weapon (no appearance copies)"));
		}
		V.Rules.Add(MakeRule(1, TEXT("사본 존재·로드"), MoveTemp(E)));
	}

	// (2) 사본 의존성에 복제 세트 원본 없음
	{
		TArray<FString> E;
		int32 Checked = 0;
		for (const FTunerWeaponGraphNode& Node : Graph.Nodes)
		{
			if (!IsUsable(&Node))
			{
				E.Add(FString::Printf(TEXT("%s: skipped (no node)"), *Node.Role.ToString()));
				continue;
			}
			++Checked;
			for (const FString& Dep : Node.DestDependencies)
			{
				if (Sources.Contains(Dep))
				{
					E.Add(Fail(FString::Printf(TEXT("%s still depends on original %s"), *ShortName(Node.DestPackage), *Dep)));
				}
			}
		}
		E.Insert(FString::Printf(TEXT("%d copies checked against %d originals"), Checked, Sources.Num()), 0);
		V.Rules.Add(MakeRule(2, TEXT("원본 참조 없음"), MoveTemp(E)));
	}

	// (3) 사슬 완결(CDO 실효값)
	{
		TArray<FString> E;
		for (const FTunerWeaponChainLink& Link : Chain)
		{
			const FString Label = FString::Printf(TEXT("%s.%s -> %s"), *Link.FromRole.ToString(), *Link.PropertyPath, *Link.ToRole.ToString());
			if (!IsUsable(FindNode(Graph, Link.FromRole)))
			{
				E.Add(FString::Printf(TEXT("%s: skipped (no node)"), *Label));
				continue;
			}
			const FTunerWeaponGraphNode* ToNode = FindNode(Graph, Link.ToRole);
			const FTunerWeaponGraphLink* Actual = Graph.Links.FindByPredicate([&Link](const FTunerWeaponGraphLink& L)
			{
				return L.FromRole == Link.FromRole && L.PropertyPath == Link.PropertyPath;
			});
			if (!Actual)
			{
				E.Add(Fail(FString::Printf(TEXT("%s: link not read"), *Label)));
				continue;
			}
			if (!Actual->ReadError.IsEmpty())
			{
				E.Add(Fail(FString::Printf(TEXT("%s: %s"), *Label, *Actual->ReadError)));
				continue;
			}
			const FString Targets = Actual->TargetPackages.IsEmpty() ? TEXT("(none)") : FString::Join(Actual->TargetPackages, TEXT(", "));
			TArray<FString> Originals;
			for (const FString& Target : Actual->TargetPackages)
			{
				if (Sources.Contains(Target))
				{
					Originals.Add(Target);
				}
			}
			if (!Originals.IsEmpty())
			{
				E.Add(Fail(FString::Printf(TEXT("%s: points to original %s"), *Label, *FString::Join(Originals, TEXT(", ")))));
			}
			else if (!ToNode || !Actual->TargetPackages.Contains(ToNode->DestPackage))
			{
				E.Add(Fail(FString::Printf(TEXT("%s: expected %s, got %s"), *Label, ToNode ? *ToNode->DestPackage : TEXT("(no node)"), *Targets)));
			}
			else
			{
				E.Add(FString::Printf(TEXT("%s: %s"), *Label, *Targets));
			}
		}
		V.Rules.Add(MakeRule(3, TEXT("사슬 완결"), MoveTemp(E)));
	}

	// (4) 수치
	{
		TArray<FString> E;
		if (Graph.Stats.IsEmpty())
		{
			E.Add(Fail(TEXT("no generated stats")));
		}
		for (const FTunerWeaponGraphStat& Stat : Graph.Stats)
		{
			const FString Name = Stat.StatId.ToString();
			const FTunerWeaponGraphNode* Node = Graph.Nodes.FindByPredicate([&Stat](const FTunerWeaponGraphNode& N) { return N.DestPackage == Stat.Package; });
			if (!IsUsable(Node))
			{
				E.Add(FString::Printf(TEXT("%s: skipped (no node)"), *Name));
				continue;
			}
			if (!Stat.bRead)
			{
				E.Add(Fail(FString::Printf(TEXT("%s: cannot read (%s)"), *Name, *Stat.ReadError)));
			}
			else if (Stat.Expected.IsSet())
			{
				if (FMath::Abs(Stat.Value - Stat.Expected.GetValue()) > ValueTolerance)
				{
					E.Add(Fail(FString::Printf(TEXT("%s = %g, expected %g"), *Name, Stat.Value, Stat.Expected.GetValue())));
				}
				else
				{
					E.Add(FString::Printf(TEXT("%s = %g (expected)"), *Name, Stat.Value));
				}
			}
			else if (!Stat.RangeError.IsEmpty())
			{
				E.Add(Fail(FString::Printf(TEXT("%s = %g out of safe range (%s)"), *Name, Stat.Value, *Stat.RangeError)));
			}
			else
			{
				E.Add(FString::Printf(TEXT("%s = %g (no expected value, in range)"), *Name, Stat.Value));
			}
		}
		// 색(S6.5): 값만 본다. 화면 반영은 PIE로 따로 확인.
		if (Graph.ExpectedTint.IsSet())
		{
			const FLinearColor& Want = Graph.ExpectedTint.GetValue();
			const FTunerWeaponGraphNode* MaterialNode = FindNode(Graph, TEXT("Material"));
			if (!Graph.bHasAppearance)
			{
				E.Add(Fail(FString::Printf(TEXT("tint %s expected but appearance was not copied"), *Want.ToString())));
			}
			else if (!IsUsable(MaterialNode))
			{
				E.Add(TEXT("tint: skipped (no node)"));
			}
			else if (!Graph.TintValue.IsSet())
			{
				E.Add(Fail(TEXT("tint: cannot read material parameter")));
			}
			else if (!Graph.TintValue.GetValue().Equals(Want, TintTolerance))
			{
				E.Add(Fail(FString::Printf(TEXT("tint = %s, expected %s"), *Graph.TintValue.GetValue().ToString(), *Want.ToString())));
			}
			else
			{
				E.Add(FString::Printf(TEXT("tint = %s (expected, value only)"), *Graph.TintValue.GetValue().ToString()));
			}
		}
		else if (Graph.TintValue.IsSet())
		{
			E.Add(FString::Printf(TEXT("tint = %s (no expected value)"), *Graph.TintValue.GetValue().ToString()));
		}
		V.Rules.Add(MakeRule(4, TEXT("수치"), MoveTemp(E)));
	}

	// (5) 원본 불변: dirty 0 + p4 열림 0(Lyra 원본은 p4 읽기 전용이라 열리지 않았으면 디스크 값 불변)
	{
		TArray<FString> E;
		if (!Graph.bSourceControlAvailable)
		{
			E.Add(Fail(TEXT("revision control unavailable: cannot confirm originals are not opened")));
		}
		int32 Clean = 0;
		for (const FTunerWeaponGraphNode& Node : Graph.Nodes)
		{
			if (Node.bSourceDirty)
			{
				E.Add(Fail(FString::Printf(TEXT("original modified in memory (dirty) %s"), *Node.SourcePackage)));
			}
			if (Node.bSourceOpened)
			{
				E.Add(Fail(FString::Printf(TEXT("original opened in p4 %s"), *Node.SourcePackage)));
			}
			if (!Node.bSourceDirty && !Node.bSourceOpened)
			{
				++Clean;
			}
		}
		E.Insert(FString::Printf(TEXT("%d/%d originals not dirty and not opened"), Clean, Graph.Nodes.Num()), 0);
		V.Rules.Add(MakeRule(5, TEXT("원본 불변"), MoveTemp(E)));
	}

	// (6) 이름·폴더·Id·중복
	{
		TArray<FString> E;
		const FString Folder = Graph.DestRoot + TEXT("/") + Graph.WeaponId;
		TValueOrError<void, FString> Format = CheckWeaponIdFormat(Graph.WeaponId);
		if (Format.HasError())
		{
			E.Add(Fail(Format.GetError()));
		}
		for (const FString& Other : Graph.OtherFolders)
		{
			if (Other.Equals(Graph.WeaponId, ESearchCase::IgnoreCase))
			{
				E.Add(Fail(FString::Printf(TEXT("duplicate weapon folder %s/%s"), *Graph.DestRoot, *Other)));
			}
		}
		for (const FString& Reserved : Graph.ReservedIds)
		{
			if (Reserved.Equals(Graph.WeaponId, ESearchCase::IgnoreCase))
			{
				E.Add(Fail(FString::Printf(TEXT("weapon id same as existing weapon %s"), *Reserved)));
			}
		}
		TSet<FString> Expected;
		for (const FTunerWeaponGraphNode& Node : Graph.Nodes)
		{
			TValueOrError<FString, FString> Name = MakeDestPackageName(Node.SourcePackage, Graph.BaseWeapon, Graph.WeaponId, Folder);
			if (Name.HasError())
			{
				E.Add(Fail(Name.GetError()));
				continue;
			}
			Expected.Add(Name.GetValue());
			if (FPackageName::GetLongPackagePath(Node.DestPackage) != Folder)
			{
				E.Add(Fail(FString::Printf(TEXT("%s is outside folder %s"), *Node.DestPackage, *Folder)));
			}
			else if (Node.DestPackage != Name.GetValue())
			{
				E.Add(Fail(FString::Printf(TEXT("%s should be named %s"), *Node.DestPackage, *ShortName(Name.GetValue()))));
			}
		}
		for (const FString& Package : Graph.FolderPackages)
		{
			if (!Expected.Contains(Package))
			{
				E.Add(Fail(FString::Printf(TEXT("unexpected package in weapon folder %s"), *Package)));
			}
		}
		E.Insert(FString::Printf(TEXT("folder %s, %d packages in folder"), *Folder, Graph.FolderPackages.Num()), 0);
		V.Rules.Add(MakeRule(6, TEXT("이름·폴더"), MoveTemp(E)));
	}

	// (7) 전투 프로필이 사본 무기 인스턴스 클래스를 가리킴(v0.7 S6)
	{
		TArray<FString> E;
		if (!Graph.bHasCombat)
		{
			E.Add(TEXT("no combat profile copy (not applicable: no recoil/burst)"));
		}
		else if (!IsUsable(FindNode(Graph, CombatProfileRole)))
		{
			E.Add(TEXT("combat profile: skipped (no node, see (1))"));
		}
		else if (!Graph.CombatReadError.IsEmpty())
		{
			E.Add(Fail(FString::Printf(TEXT("combat profile: %s"), *Graph.CombatReadError)));
		}
		else if (Graph.CombatClassPath == Graph.ExpectedCombatClassPath && !Graph.ExpectedCombatClassPath.IsEmpty())
		{
			E.Add(FString::Printf(TEXT("WeaponInstanceClass = %s"), *Graph.CombatClassPath));
		}
		else
		{
			const FString Points = Graph.CombatClassPath.IsEmpty() ? TEXT("(none)") : Graph.CombatClassPath;
			const bool bOriginal = Sources.Contains(FPackageName::ObjectPathToPackageName(Graph.CombatClassPath));
			E.Add(Fail(FString::Printf(TEXT("WeaponInstanceClass points to %s%s, expected %s"), *Points,
				bOriginal ? TEXT(" (original weapon: recoil would apply to the base weapon)") : TEXT(""), *Graph.ExpectedCombatClassPath)));
		}
		V.Rules.Add(MakeRule(7, TEXT("전투 프로필 대상"), MoveTemp(E)));
	}

	V.bPassed = !V.Rules.ContainsByPredicate([](const FTunerWeaponRuleResult& R) { return !R.bPassed; });
	V.Markdown = BuildMarkdown(V);
	return V;
}

TValueOrError<FTunerWeaponGraph, FString> LyraTuner::Weapon::GatherWeaponGraph(const FString& WeaponId,
	const TArray<FTunerStatOverride>& ExpectedStats, const FString& DestRoot, const FString& ExpectedTint)
{
	using namespace LyraTunerWeaponValidateImpl;

	FTunerWeaponGraph Graph;
	Graph.WeaponId = WeaponId;
	Graph.DestRoot = DestRoot;
	const FString Folder = DestRoot + TEXT("/") + WeaponId;

	// 기반 무기: 사본이 가장 많이 있는 복제 표.
	const FTunerWeaponCopyTable* Table = nullptr;
	int32 BestCount = 0;
	for (const FName Base : GetSupportedBaseWeapons())
	{
		const FTunerWeaponCopyTable* Candidate = FindCopyTable(Base);
		int32 Count = 0;
		for (const FTunerWeaponCopySource& Copy : Candidate->Copies)
		{
			TValueOrError<FString, FString> Dest = MakeDestPackageName(Copy.SourcePackage, Base, WeaponId, Folder);
			Count += (Dest.HasValue() && FPackageName::DoesPackageExist(Dest.GetValue())) ? 1 : 0;
		}
		if (Count > BestCount)
		{
			BestCount = Count;
			Table = Candidate;
		}
	}
	if (!Table)
	{
		return MakeError(FString::Printf(TEXT("Unknown generated weapon '%s': no copied assets in %s"), *WeaponId, *Folder));
	}
	Graph.BaseWeapon = Table->BaseWeapon;

	TValueOrError<TOptional<FLinearColor>, FString> Tint = ParseTint(ExpectedTint);
	if (Tint.HasError())
	{
		return MakeError(Tint.StealError());
	}
	Graph.ExpectedTint = Tint.GetValue();

	// 외형 사본이 하나라도 있으면 외형 노드 3개를 모두 넣는다(일부만 있으면 (1)에서 실패, S6.5).
	TArray<FTunerWeaponCopySource> Copies = Table->Copies;
	TArray<FTunerWeaponChainLink> Chain = Table->Chain;
	for (const FTunerWeaponCopySource& Copy : Table->AppearanceCopies)
	{
		TValueOrError<FString, FString> Dest = MakeDestPackageName(Copy.SourcePackage, Table->BaseWeapon, WeaponId, Folder);
		Graph.bHasAppearance |= Dest.HasValue() && FPackageName::DoesPackageExist(Dest.GetValue());
	}
	if (Graph.bHasAppearance)
	{
		Copies.Append(Table->AppearanceCopies);
		Chain.Append(Table->AppearanceChain);
	}
	// 전투 프로필 사본(v0.7 S6)
	Graph.bHasCombat = HasCombatCopy(*Table, WeaponId, Folder);
	if (Graph.bHasCombat)
	{
		Copies.Append(Table->CombatCopies);
		Graph.ExpectedCombatClassPath = MakeCopyClassPath(*Table, WeaponInstanceRole, WeaponId, Folder);
	}

	ISourceControlModule& Scc = ISourceControlModule::Get();
	Graph.bSourceControlAvailable = Scc.IsEnabled() && Scc.GetProvider().IsAvailable();
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();

	// 노드
	TMap<FName, UObject*> Loaded;
	for (const FTunerWeaponCopySource& Copy : Copies)
	{
		FTunerWeaponGraphNode& Node = Graph.Nodes.AddDefaulted_GetRef();
		Node.Role = Copy.Role;
		Node.SourcePackage = Copy.SourcePackage;
		Node.DestPackage = MakeDestPackageName(Copy.SourcePackage, Table->BaseWeapon, WeaponId, Folder).GetValue();
		Node.bDestExists = FPackageName::DoesPackageExist(Node.DestPackage);
		if (Node.bDestExists)
		{
			if (UObject* Asset = LoadMainAsset(Node.DestPackage))
			{
				Node.bDestLoaded = true;
				Loaded.Add(Copy.Role, Asset);
			}
			TArray<FName> Dependencies;
			Registry.GetDependencies(FName(*Node.DestPackage), Dependencies);
			for (const FName Dependency : Dependencies)
			{
				const FString Dep = Dependency.ToString();
				if (!Dep.StartsWith(TEXT("/Script/")))
				{
					Node.DestDependencies.Add(Dep);
				}
			}
		}
		const UPackage* SourcePackage = FindPackage(nullptr, *Copy.SourcePackage);
		Node.bSourceDirty = SourcePackage && SourcePackage->IsDirty();
		if (Graph.bSourceControlAvailable)
		{
			const FString Filename = USourceControlHelpers::PackageFilename(Copy.SourcePackage);
			FSourceControlStatePtr State = Scc.GetProvider().GetState(Filename, EStateCacheUsage::ForceUpdate);
			Node.bSourceOpened = State.IsValid() && (State->IsCheckedOut() || State->IsAdded() || State->IsDeleted());
		}
	}

	// 사슬 링크(BP는 CDO 실효값)
	for (const FTunerWeaponChainLink& Link : Chain)
	{
		FTunerWeaponGraphLink& Out = Graph.Links.AddDefaulted_GetRef();
		Out.FromRole = Link.FromRole;
		Out.PropertyPath = Link.PropertyPath;
		Out.ToRole = Link.ToRole;
		UObject* const* Asset = Loaded.Find(Link.FromRole);
		if (Link.PropertyPath.StartsWith(TEXT("@")))
		{
			if (!Asset)
			{
				Out.ReadError = TEXT("no loaded asset");
				continue;
			}
			ReadSpecialLink(*Asset, Link.PropertyPath, Out.TargetPackages, Out.ReadError);
			continue;
		}
		UObject* Container = Asset ? LinkContainer(*Asset) : nullptr;
		if (!Container)
		{
			Out.ReadError = TEXT("no loaded asset");
			continue;
		}
		TArray<FString> Segments;
		Link.PropertyPath.ParseIntoArray(Segments, TEXT("."));
		WalkPath(Container, Container->GetClass(), Segments, 0, /*bOptional*/ false, Out.TargetPackages, Out.ReadError);
	}

	// 외형 색(MI 사본에 오버라이드된 값만)
	if (Graph.bHasAppearance && !Table->TintParameter.IsNone())
	{
		UObject* const* MaterialAsset = Loaded.Find(TEXT("Material"));
		const UMaterialInstanceConstant* Material = MaterialAsset ? Cast<UMaterialInstanceConstant>(*MaterialAsset) : nullptr;
		FLinearColor Value;
		if (Material && Material->GetVectorParameterValue(FHashedMaterialParameterInfo(Table->TintParameter), Value, /*bOveriddenOnly*/ true))
		{
			Graph.TintValue = Value;
		}
	}

	// 전투 프로필 대상 클래스
	if (Graph.bHasCombat)
	{
		UObject* const* ProfileAsset = Loaded.Find(CombatProfileRole);
		const UTunerCombatProfile* Profile = ProfileAsset ? Cast<UTunerCombatProfile>(*ProfileAsset) : nullptr;
		if (Profile)
		{
			Graph.CombatClassPath = Profile->WeaponInstanceClass.ToSoftObjectPath().ToString();
		}
		else
		{
			Graph.CombatReadError = TEXT("copy is not a combat profile or failed to load");
		}
	}

	// 스탯: 기대 목록은 복제 표 기준(레지스트리에 등록 안 됐으면 읽기 실패로 드러난다).
	const TArray<FTunerStatDesc> Descs = MakeGeneratedStatDescs(Table->BaseWeapon, WeaponId, Folder);
	const FString BasePrefix = Table->BaseWeapon.ToString() + TEXT(".");
	const FString NewPrefix = WeaponId + TEXT(".");
	TMap<FName, double> Expected;
	for (const FTunerStatOverride& Override : ExpectedStats)
	{
		FString Name = Override.StatId.ToString();
		if (Name.StartsWith(BasePrefix, ESearchCase::CaseSensitive))
		{
			Name = NewPrefix + Name.RightChop(BasePrefix.Len());
		}
		const FName NewId(*Name);
		if (!Descs.ContainsByPredicate([NewId](const FTunerStatDesc& D) { return D.StatId == NewId; }))
		{
			return MakeError(FString::Printf(TEXT("Expected stat '%s' is not a stat of %s"), *Override.StatId.ToString(), *WeaponId));
		}
		Expected.Add(NewId, Override.Value);
	}
	for (const FTunerStatDesc& Desc : Descs)
	{
		FTunerWeaponGraphStat& Stat = Graph.Stats.AddDefaulted_GetRef();
		Stat.StatId = Desc.StatId;
		Stat.Package = FPackageName::ObjectPathToPackageName(Desc.ObjectPath);
		if (!FTunerStatRegistry::Find(Desc.StatId))
		{
			Stat.ReadError = TEXT("stat not registered");
		}
		else
		{
			TValueOrError<double, FString> Read = LyraTuner::ReadStat(Desc.StatId);
			if (Read.HasValue())
			{
				Stat.bRead = true;
				Stat.Value = Read.GetValue();
				TValueOrError<void, FString> Range = LyraTuner::CheckValue(Desc, Stat.Value);
				if (Range.HasError())
				{
					Stat.RangeError = Range.GetError();
				}
			}
			else
			{
				Stat.ReadError = Read.GetError();
			}
		}
		if (const double* Value = Expected.Find(Desc.StatId))
		{
			Stat.Expected = *Value;
		}
		else if (ExpectedStats.IsEmpty() && Stat.bRead && !Stat.RangeError.IsEmpty())
		{
			// 기대값 없는 단독 검증(v0.7 S6 리뷰 R2): 기반 무기 값을 그대로 복제한 스탯은 범위 밖이어도 기대값 = 기반 값으로 본다.
			// 예: CP_Pistol의 BurstCooldown 0(점사 끔)은 안전 범위 0.1~1.0 밖이지만 기반과 같으면 정상 복제다.
			const FName BaseId(*(BasePrefix + Desc.StatId.ToString().RightChop(NewPrefix.Len())));
			TValueOrError<double, FString> Base = LyraTuner::ReadStat(BaseId);
			if (Base.HasValue() && FMath::Abs(Base.GetValue() - Stat.Value) <= ValueTolerance)
			{
				Stat.Expected = Base.GetValue();
			}
		}
		else if (!ExpectedStats.IsEmpty())
		{
			// 레시피에 없는 스탯은 기반 무기 값 그대로 복제됐어야 한다.
			const FName BaseId(*(BasePrefix + Desc.StatId.ToString().RightChop(NewPrefix.Len())));
			TValueOrError<double, FString> Base = LyraTuner::ReadStat(BaseId);
			if (Base.HasError())
			{
				return MakeError(FString::Printf(TEXT("Cannot read base stat %s: %s"), *BaseId.ToString(), *Base.GetError()));
			}
			Stat.Expected = Base.GetValue();
		}
	}

	// 폴더 안 패키지
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(FName(*Folder), Assets, /*bRecursive*/ true);
	for (const FAssetData& Asset : Assets)
	{
		Graph.FolderPackages.AddUnique(Asset.PackageName.ToString());
	}

	// 다른 무기 폴더(디스크)
	FString RootDir;
	if (FPackageName::TryConvertLongPackageNameToFilename(DestRoot, RootDir))
	{
		TArray<FString> SubDirs;
		IFileManager::Get().FindFiles(SubDirs, *FPaths::Combine(RootDir, TEXT("*")), /*Files*/ false, /*Directories*/ true);
		for (const FString& Dir : SubDirs)
		{
			if (!Dir.StartsWith(TEXT("_")) && Dir != WeaponId)
			{
				Graph.OtherFolders.Add(Dir);
			}
		}
	}

	// 생성 무기가 아닌 무기 Id
	for (const FName Weapon : LyraTuner::Spread::GetSupportedWeapons())
	{
		// 시뮬 표에는 생성 무기도 등록된다(S5) -> 빼지 않으면 자기 Id와 중복으로 (6) 실패.
		if (LyraTuner::Spread::IsGeneratedWeapon(Weapon))
		{
			continue;
		}
		Graph.ReservedIds.AddUnique(Weapon.ToString());
	}
	for (const FName Base : GetSupportedBaseWeapons())
	{
		Graph.ReservedIds.AddUnique(Base.ToString());
	}
	for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
	{
		FString Prefix;
		FString Rest;
		if (!FTunerStatRegistry::IsGenerated(Desc.StatId) && Desc.StatId.ToString().Split(TEXT("."), &Prefix, &Rest))
		{
			Graph.ReservedIds.AddUnique(Prefix);
		}
	}
	return MakeValue(MoveTemp(Graph));
}

TValueOrError<FTunerWeaponValidation, FString> LyraTuner::Weapon::ValidateWeapon(const FString& WeaponId,
	const TArray<FTunerStatOverride>& ExpectedStats, const FString& DestRoot, const FString& ExpectedTint)
{
	TValueOrError<FTunerWeaponGraph, FString> Graph = GatherWeaponGraph(WeaponId, ExpectedStats, DestRoot, ExpectedTint);
	if (Graph.HasError())
	{
		return MakeError(Graph.StealError());
	}
	const FTunerWeaponCopyTable* Table = FindCopyTable(Graph.GetValue().BaseWeapon);
	check(Table);
	FTunerWeaponValidation Result = ValidateWeaponGraph(Graph.GetValue(), *Table);
	UE_LOG(LogLyraTunerWeaponValidate, Log, TEXT("%s"), *Result.Markdown);
	return MakeValue(MoveTemp(Result));
}
