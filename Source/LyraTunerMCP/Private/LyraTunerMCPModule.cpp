#include "LyraTunerToolset.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FLyraTunerMCPModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(ULyraTunerToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		UToolsetRegistry::UnregisterToolsetClass(ULyraTunerToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FLyraTunerMCPModule, LyraTunerMCP);
