#include "APIEnvir.h"
#include "ACAPinc.h"

#include "BSDDPalette.hpp"
#include "BSDDIfcExport.hpp"

static constexpr short AddOnInfoResID = 32000;
static constexpr short MenuResID = 32500;
static constexpr short MenuPromptResID = 32600;
static constexpr short IfcMenuResID = 32501;
static constexpr short CommandIndex = 1;

static void SetIfcExportEnabled(bool enabled)
{
	const GSErrCode result = BSDDIfcExport::SetEnabled(enabled);
	if (result != NoError) {
		ACAPI_WriteReport("bSDD IFC: could not change hook registration (%d).", false, result);
		return;
	}

	API_MenuItemRef item {};
	item.menuResID = IfcMenuResID;
	item.itemIndex = CommandIndex;
	GSFlags flags {};
	if (ACAPI_MenuItem_GetMenuItemFlags(&item, &flags) == NoError) {
		const GSFlags checked = API_MenuItemChecked;
		flags = enabled ? flags | checked : flags & ~checked;
		ACAPI_MenuItem_SetMenuItemFlags(&item, &flags);
	}
}

static void OpenBSDDPalette()
{
	if (!BSDDPalette::HasInstance()) {
		BSDDPalette::CreateInstance();
	}

	BSDDPalette::GetInstance().Show();
}

GSErrCode MenuCommandHandler(const API_MenuParams* menuParams)
{
	if (menuParams->menuItemRef.itemIndex != CommandIndex) {
		return NoError;
	}

	switch (menuParams->menuItemRef.menuResID) {
	case MenuResID:
		OpenBSDDPalette();
		break;
	case IfcMenuResID:
		SetIfcExportEnabled(!BSDDIfcExport::IsEnabled());
		break;

	default:
		break;
	}

	return NoError;
}

API_AddonType CheckEnvironment(API_EnvirParams* envir)
{
	RSGetIndString(&envir->addOnInfo.name, AddOnInfoResID, 1, ACAPI_GetOwnResModule());
	RSGetIndString(&envir->addOnInfo.description, AddOnInfoResID, 2, ACAPI_GetOwnResModule());

	return APIAddon_Preload;
}

GSErrCode RegisterInterface(void)
{
	const GSErrCode err = ACAPI_MenuItem_RegisterMenu(MenuResID, MenuPromptResID, MenuCode_UserDef, MenuFlag_Default);
	if (err != NoError) {
		return err;
	}
	return ACAPI_MenuItem_RegisterMenu(IfcMenuResID, 0, MenuCode_UserDef, MenuFlag_Default);
}

GSErrCode Initialize(void)
{
	GSErrCode err = ACAPI_MenuItem_InstallMenuHandler(MenuResID, MenuCommandHandler);
	if (err != NoError) {
		return err;
	}

	err = BSDDPalette::RegisterPaletteControlCallBack();
	if (err != NoError) {
		return err;
	}
	err = ACAPI_MenuItem_InstallMenuHandler(IfcMenuResID, MenuCommandHandler);
	if (err != NoError) {
		return err;
	}

	ACAPI_KeepInMemory(true);
	SetIfcExportEnabled(true);
	return NoError;
}

GSErrCode FreeData(void)
{
	return BSDDIfcExport::SetEnabled(false);
}
