#include "Modules/ModuleManager.h"

#include "Accessors/TunerCombatProfileAccessor.h"
#include "Accessors/TunerMagazineAccessor.h"
#include "Accessors/TunerPropertyPathAccessor.h"
#include "TunerRecoilSim.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponPlan.h"

class FLyraTunerEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FTunerStatRegistry::RegisterAccessor(MakeShared<FTunerPropertyPathAccessor>());
		FTunerStatRegistry::RegisterAccessor(MakeShared<FTunerMagazineAccessor>());
		FTunerStatRegistry::RegisterAccessor(MakeShared<FTunerCombatProfileAccessor>());
		// 생성 무기(v0.6)의 스탯을 디스크의 /LyraTuner/Generated/<Id>/에서 찾아 등록한다(재시작 후에도 유지).
		LyraTuner::Weapon::RegisterGeneratedWeapons();
	}

	virtual void ShutdownModule() override
	{
		FTunerStatRegistry::UnregisterAccessor(FTunerPropertyPathAccessor::TypeName);
		FTunerStatRegistry::UnregisterAccessor(FTunerMagazineAccessor::TypeName);
		FTunerStatRegistry::UnregisterAccessor(LyraTuner::Recoil::GetAccessorType());
	}
};

IMPLEMENT_MODULE(FLyraTunerEditorModule, LyraTunerEditor);
