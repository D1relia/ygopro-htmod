#include <cwchar>
#include "../game.h"
#include "../data_manager.h"
#include "CGUISkinSystem.h"

namespace {
video::SColor getCardTypeAccentColor(unsigned int type) {
	if(type & TYPE_LINK)    return video::SColor(255, 37, 137, 245);  // 连接：深海蓝
	if(type & TYPE_XYZ)     return video::SColor(255, 218, 178, 72);  // 超量：暗鎏金
	if(type & TYPE_SYNCHRO) return video::SColor(255, 226, 232, 240); // 同步：珍珠白
	if(type & TYPE_FUSION)  return video::SColor(255, 168, 85, 247);  // 融合：亮紫
	if(type & TYPE_RITUAL)  return video::SColor(255, 96, 165, 250);  // 仪式：天蓝
	if(type & TYPE_SPELL)   return video::SColor(255, 20, 184, 166);  // 魔法：翠青
	if(type & TYPE_TRAP)    return video::SColor(255, 236, 72, 153);  // 陷阱：洋红
	if(type & TYPE_NORMAL)  return video::SColor(255, 234, 197, 110); // 通常怪兽：暖黄
	return video::SColor(255, 234, 138, 62);                          // 效果怪兽：暖橙棕
}
}

namespace {
class ScopedWorkingDirectory {
public:
	ScopedWorkingDirectory(io::IFileSystem* fs) : fs(fs), oldpath(fs->getWorkingDirectory()) {}
	~ScopedWorkingDirectory() {
		fs->changeWorkingDirectoryTo(oldpath);
	}

private:
	io::IFileSystem* fs;
	io::path oldpath;
};
}

CGUISkinSystem::CGUISkinSystem(core::string<wchar_t> path,IrrlichtDevice *dev) {
	device = dev;
	skinsPath = path;
	fs = dev->getFileSystem();	
	this->loadSkinList();
	
	
}
core::array<core::stringw> CGUISkinSystem::listSkins() {
	return skinsList;
}
// This is our version of the skinloader

// Generate a list of all directory names in skinsPath that have a skin.xml in them
// Don't rely on working directory going in.
// Careful with changeworkingdirectoryto and relative paths,
// remember that they are relative to the CURRENT working directory
bool CGUISkinSystem::loadSkinList() {
	io::IFileList *fileList;
	int i;
	ScopedWorkingDirectory cwd(fs);
	if(!fs->changeWorkingDirectoryTo(skinsPath))
		return false;
	fileList = fs->createFileList();
	i = fileList->getFileCount();
	core::stringw tmp;
	while(i--) {
		// Check only directories, skip . and ..
		// Side effect, on linux this ignores hidden directories
		if(fileList->isDirectory(i) && !fileList->getFileName(i).equalsn(".",1)) {
			if(fs->existFile(fileList->getFileName(i) + SKINSYSTEM_SKINFILE)) {
				tmp = fileList->getFileName(i);
				skinsList.push_back(tmp);						
			}
			
		}
	}	
	fileList->drop();
	if(skinsList.size() > 0) 
		return true;
	else 
		return false;
}
gui::CGUIProgressBar *CGUISkinSystem::addProgressBar(gui::IGUIElement *parent,core::rect<s32> rect, bool bindColorsToSkin) {
	gui::CGUIProgressBar* bar = new gui::CGUIProgressBar(parent,device->getGUIEnvironment(), rect,bindColorsToSkin);
	//gui::CImageGUISkin* skin = (gui::CImageGUISkin*)device->getGUIEnvironment()->getSkin();
	parent->addChild(bar);    
	bar->drop();
	return bar;
}


bool CGUISkinSystem::populateTreeView(gui::IGUITreeView *control,const core::stringc& skinname) {
	bool ret = false;
	ScopedWorkingDirectory cwd(fs);
	if(!fs->changeWorkingDirectoryTo(skinsPath))
		return ret;
	registry = new CXMLRegistry(fs);	
	if(!registry->loadFile(SKINSYSTEM_SKINFILE,skinname.c_str())) {
		delete registry;
		registry = NULL;
		return ret;
	}
	ret = registry->populateTreeView(control);
	delete registry;
	registry = NULL;
	return ret;
}

void CGUISkinSystem::ParseGUIElementStyle(gui::SImageGUIElementStyle& elem, const core::stringc& name, bool nullcolors) {
	core::stringw context;
	core::stringc ctmp,err = "";
	context = L"Skin/"; 
	context += name;
	core::rect<u32> box;
	video::SColor col;
	ctmp = registry->getValueAsCStr(L"texture",context.c_str());
	if(!ctmp.size()) 
		err += "Could not load texture property from skin file";	
	
	elem.Texture = device->getVideoDriver()->getTexture(ctmp);	
	
	box = registry->getValueAsRect((context + "/SrcBorder").c_str());
	elem.SrcBorder.Top = box.UpperLeftCorner.X;
	elem.SrcBorder.Left = box.UpperLeftCorner.Y;
	elem.SrcBorder.Bottom = box.LowerRightCorner.X;
	elem.SrcBorder.Right = box.LowerRightCorner.Y;
	
	box = registry->getValueAsRect((context + "/DstBorder").c_str());
	elem.DstBorder.Top = box.UpperLeftCorner.X;
	elem.DstBorder.Left = box.UpperLeftCorner.Y;
	elem.DstBorder.Bottom = box.LowerRightCorner.X;
	elem.DstBorder.Right = box.LowerRightCorner.Y;	
	if(nullcolors)
		elem.Color = video::SColor(0);
	col = registry->getValueAsColor((context +"/Color").c_str());
	if(col != video::SColor(0))
		elem.Color = col;
	else {
		col = registry->getValueAsColor((context +"/Colour").c_str());
		if(col != video::SColor(0))
			elem.Color = col;
	}
}

// Because my 'xmlloader/registry', already has the data access components
// We skip the 'configreader and skinloader' steps and just load right from the registry into the skin config
// Then create the skin from that, and set it up
// TO maintain compatability in case of upgrades
// We dont touch the iterface to the skin itself.

gui::CImageGUISkin* CGUISkinSystem::loadSkinFromFile(const c8 *skinname) {	
	gui::CImageGUISkin* skin ;
	gui::SImageGUISkinConfig skinConfig;
	gui::EGUI_SKIN_TYPE fallbackType;
	gui::IGUISkin *fallbackSkin;
	
	s32 i,x;
	core::stringc tmp;
	core::stringw wtmp;
	core::stringc path = "./";
	path += skinname;
	if(!registry->loadFile(SKINSYSTEM_SKINFILE,path.c_str())) {
		return NULL;
	}	
	// Easiest way to see if an xml is loading correctly
	// is to make the registry write out the root node and see what comes out.
	//registry->writeFile("Skin",".");
	
	// To switch on the fly, we have to set the skin to the fallback skin first	
	tmp = registry->getValueAsCStr(L"skin",L"Skin/Properties/Fallback");
	// Always default to metalic
	fallbackType = gui::EGST_WINDOWS_METALLIC;
	if(tmp.equals_ignore_case("EGST_WINDOWS_CLASSIC"))
		fallbackType = gui::EGST_WINDOWS_CLASSIC;
	else if(tmp.equals_ignore_case("EGST_BURNING_SKIN"))
		fallbackType = gui::EGST_BURNING_SKIN;	
	// I'm not dealing with the 'unknown skin'
	fallbackSkin = device->getGUIEnvironment()->createSkin(fallbackType);
	device->getGUIEnvironment()->setSkin(fallbackSkin);
	fallbackSkin->drop();

	skin = new gui::CImageGUISkin(device->getVideoDriver(), device->getGUIEnvironment()->getSkin());
	fs->changeWorkingDirectoryTo(path.c_str());
	ParseGUIElementStyle(skinConfig.Button,"Button");
	ParseGUIElementStyle(skinConfig.ButtonPressed, "Button/Pressed");
	ParseGUIElementStyle(skinConfig.ButtonDisabled, "Button/ButtonDisabled");
    ParseGUIElementStyle(skinConfig.SunkenPane, "SunkenPane");
    ParseGUIElementStyle(skinConfig.Window, "Window");
    ParseGUIElementStyle(skinConfig.ProgressBar, "ProgressBar",true);
    ParseGUIElementStyle(skinConfig.ProgressBarFilled, "ProgressBar/Filled",true);
	ParseGUIElementStyle(skinConfig.TabBody,"TabControl");
	ParseGUIElementStyle(skinConfig.TabButton,"TabControl/TabButton");
	ParseGUIElementStyle(skinConfig.TabButtonPressed,"TabControl/TabButtonPressed");
	ParseGUIElementStyle(skinConfig.MenuBar,"MenuBar");
	ParseGUIElementStyle(skinConfig.MenuPane,"MenuBar/MenuPane");
	ParseGUIElementStyle(skinConfig.MenuPressed,"MenuBar/MenuPressed");
	ParseGUIElementStyle(skinConfig.CheckBox,"CheckBox");
	ParseGUIElementStyle(skinConfig.CheckBoxDisabled,"CheckBox/CheckBoxDisabled");
	ParseGUIElementStyle(skinConfig.ComboBox,"ComboBox");
	ParseGUIElementStyle(skinConfig.ComboBoxDisabled,"ComboBox/ComboBoxDisabled");

	skinConfig.CheckBoxColor = registry->getValueAsColor(L"Skin/Global/CheckBoxColor");
	
	// If there was no progress bar colors set, set them in the config to the defaults
	// otherwise their 0,0,0,0. This is neccicary for the old klagui.	

	if(skinConfig.ProgressBar.Color == video::SColor(0))
		skinConfig.ProgressBar.Color = video::SColor();	
	if(skinConfig.ProgressBarFilled.Color == video::SColor(0))
		skinConfig.ProgressBarFilled.Color = video::SColor(255,255,0,0);

	// Load in the Info
	loadProperty((core::stringw)L"Name",skin);
	loadProperty((core::stringw)L"Author",skin);
	loadProperty((core::stringw)L"Version",skin);
	loadProperty((core::stringw)L"Date",skin);
	loadProperty((core::stringw)L"Desc",skin);
	skin->loadConfig(skinConfig);
	
	tmp = registry->getValueAsCStr(L"texture",L"Skin/Properties/Font");
	gui::IGUIFont *font = device->getGUIEnvironment()->getFont(tmp.c_str());
	if(font !=0) {
		device->getGUIEnvironment()->getSkin()->setFont(font, gui::EGDF_DEFAULT);
		device->getGUIEnvironment()->getSkin()->setFont(font, gui::EGDF_WINDOW);
	}
	// Get and set global alpha, problem with this, you can't set it to 0
	// He does this to make ALL the default stuff completly transparent
	// This has the downside that it whipes out things like checkbox and window button colors
	video::SColor newCol = video::SColor();
	video::SColor oldCol = newCol;
	x = registry->getValueAsInt(L"guialpha",L"Skin/Global/");
	if(x != 0) {
		i = gui::EGDC_COUNT;
		while(i--) {
			oldCol = skin->getColor((gui::EGUI_DEFAULT_COLOR)i);		
			
			newCol = oldCol;
			newCol.setAlpha(x);

			skin->setColor((gui::EGUI_DEFAULT_COLOR)i, newCol);	
		}
	}
	checkSkinColor(gui::EGDC_3D_DARK_SHADOW,L"Skin/Global/EGDC_32_DARK_SHADOW",skin);
	checkSkinColor(gui::EGDC_3D_SHADOW,L"Skin/Global/EGDC_3D_SHADOW",skin);
	checkSkinColor(gui::EGDC_3D_FACE,L"Skin/Global/EGDC_3D_FACE",skin);	
	checkSkinColor(gui::EGDC_3D_HIGH_LIGHT,L"Skin/Global/EGDC_3D_HIGH_LIGHT",skin);
	checkSkinColor(gui::EGDC_3D_LIGHT,L"Skin/Global/EGDC_3D_LIGHT",skin);
	checkSkinColor(gui::EGDC_ACTIVE_BORDER,L"Skin/Global/EGDC_ACTIVE_BORDER",skin);
	checkSkinColor(gui::EGDC_ACTIVE_CAPTION,L"Skin/Global/EGDC_ACTIVE_CAPTION",skin);
	checkSkinColor(gui::EGDC_APP_WORKSPACE,L"Skin/Global/EGDC_APP_WORKSPACE",skin);
	checkSkinColor(gui::EGDC_BUTTON_TEXT,L"Skin/Global/EGDC_BUTTON_TEXT",skin);
	checkSkinColor(gui::EGDC_GRAY_TEXT,L"Skin/Global/EGDC_GRAY_TEXT",skin);
	checkSkinColor(gui::EGDC_HIGH_LIGHT_TEXT,L"Skin/Global/EGDC_HIGH_LIGHT_TEXT",skin);
	checkSkinColor(gui::EGDC_INACTIVE_BORDER,L"Skin/Global/EGDC_INACTIVE_BORDER",skin);
	checkSkinColor(gui::EGDC_INACTIVE_CAPTION,L"Skin/Global/EGDC_INACTIVE_CAPTION",skin);
	checkSkinColor(gui::EGDC_TOOLTIP,L"Skin/Global/EGDC_TOOLTIP",skin);
	checkSkinColor(gui::EGDC_TOOLTIP_BACKGROUND,L"Skin/Global/EGDC_TOOLTIP_BACKGROUND",skin);
	checkSkinColor(gui::EGDC_SCROLLBAR,L"Skin/Global/EGDC_SCROLLBAR",skin);
	checkSkinColor(gui::EGDC_WINDOW,L"Skin/Global/EGDC_WINDOW",skin);
	checkSkinColor(gui::EGDC_WINDOW_SYMBOL,L"Skin/Global/EGDC_WINDOW_SYMBOL",skin);
	checkSkinColor(gui::EGDC_ICON,L"Skin/Global/EGDC_ICON",skin);	
	checkSkinColor(gui::EGDC_ICON_HIGH_LIGHT,L"Skin/Global/EGDC_ICON_HIGH_LIGHT",skin);
	
	
	
	checkSkinSize(gui::EGDS_WINDOW_BUTTON_WIDTH, L"Skin/Global/WindowButton",L"width",skin);	
	checkSkinSize(gui::EGDS_TITLEBARTEXT_DISTANCE_X, L"Skin/Global/Caption",L"tbardistancex",skin);
	checkSkinSize(gui::EGDS_TITLEBARTEXT_DISTANCE_Y, L"Skin/Global/Caption",L"tbardistancey",skin);
	

	return skin;
}
core:: stringw CGUISkinSystem::getProperty(core::stringw key) {
	gui::CImageGUISkin* skin = (gui::CImageGUISkin*)device->getGUIEnvironment()->getSkin();
	return skin->getProperty(key);
}

bool CGUISkinSystem::checkSkinColor(gui::EGUI_DEFAULT_COLOR colToSet,const wchar_t *context,gui::CImageGUISkin *skin) {
	video::SColor col = registry->getValueAsColor(context);
	if(col != video::SColor(0)) {
		skin->setColor(colToSet,col);
		return true;
	}
	return false;
}

bool CGUISkinSystem::checkSkinSize(gui::EGUI_DEFAULT_SIZE sizeToSet,const wchar_t *context,const wchar_t *key,gui::CImageGUISkin *skin) {
	u16 i = registry->getValueAsInt(key,context);
	if(i != 0) {
		skin->setSize(sizeToSet,i);
		return true;
	}
	return false;
}

bool CGUISkinSystem::loadProperty(core::stringw key,gui::CImageGUISkin *skin) {
	core::stringw wtmp = "Skin/Properties/";
	wtmp += key;
	wtmp = registry->getValueAsCStr(L"data",wtmp.c_str());
	if(wtmp.size()) {
		skin->setProperty(key,wtmp);
		return true;
	}
	return false;
}
bool CGUISkinSystem::applySkin(const wchar_t *skinname) {
	ScopedWorkingDirectory cwd(fs);
	core::stringc tmp = skinname;
	if(!fs->changeWorkingDirectoryTo(skinsPath))
		return false;
	registry = new CXMLRegistry(fs);
	gui::CImageGUISkin* skin = loadSkinFromFile(tmp.c_str());
    if(skin == NULL) {
		delete registry;
		registry = NULL;
		return false;
	}
	
    device->getGUIEnvironment()->setSkin(skin);
	// If we're going to switch skin we need to find all the progress bars and overwrite their colors	
    skin->drop();	
	delete registry;
	registry = NULL;
	
	return true;
}
CGUISkinSystem::~CGUISkinSystem() {
	skinsList.clear();
	

	
}
#include <IGUICheckBox.h>
#include <ICursorControl.h>
#include <cmath>
#include <algorithm>

namespace irr {
namespace gui {

CModernLightSkin::CModernLightSkin(IrrlichtDevice* device, IGUISkin* fallbackSkin)
	: Device(device), VideoDriver(device->getVideoDriver()), FallbackSkin(fallbackSkin) {
	if(FallbackSkin)
		FallbackSkin->grab();
	setColor(EGDC_3D_DARK_SHADOW,      video::SColor(255,  15,  23,  42));
	setColor(EGDC_3D_SHADOW,           video::SColor(255,  51,  65,  85));
	setColor(EGDC_3D_FACE,             video::SColor(242,  30,  41,  59));
	setColor(EGDC_3D_HIGH_LIGHT,       video::SColor(255,  71,  85, 105));
	setColor(EGDC_3D_LIGHT,            video::SColor(255,  38,  49,  68));
	setColor(EGDC_ACTIVE_BORDER,       video::SColor(220,  64,  80, 104));
	setColor(EGDC_INACTIVE_BORDER,     video::SColor(180,  51,  65,  85));
	setColor(EGDC_ACTIVE_CAPTION,      video::SColor(255, 241, 245, 249));
	setColor(EGDC_INACTIVE_CAPTION,    video::SColor(255, 226, 232, 240));
	setColor(EGDC_APP_WORKSPACE,       video::SColor(238,  22,  30,  44));
	setColor(EGDC_WINDOW,              video::SColor(238,  22,  30,  44));
	setColor(EGDC_BUTTON_TEXT,         video::SColor(255, 236, 241, 248));
	setColor(EGDC_GRAY_TEXT,           video::SColor(255, 100, 116, 139));
	setColor(EGDC_HIGH_LIGHT,          video::SColor(255,  10, 132, 255));
	setColor(EGDC_HIGH_LIGHT_TEXT,     video::SColor(255, 255, 255, 255));
	setColor(EGDC_TOOLTIP,             video::SColor(255, 241, 245, 249));
	setColor(EGDC_TOOLTIP_BACKGROUND,  video::SColor(245,  30,  41,  59));
	setColor(EGDC_SCROLLBAR,           video::SColor(110,  15,  23,  42));
	setColor(EGDC_WINDOW_SYMBOL,       video::SColor(255, 203, 213, 225));
	setColor(EGDC_ICON,                video::SColor(255, 203, 213, 225));
	setColor(EGDC_ICON_HIGH_LIGHT,     video::SColor(255, 255, 255, 255));
	setSize(EGDS_TITLEBARTEXT_DISTANCE_X, 12);
	setSize(EGDS_TITLEBARTEXT_DISTANCE_Y, 2);
}

CModernLightSkin::~CModernLightSkin() {
	if(FallbackSkin)
		FallbackSkin->drop();
}

video::SColor CModernLightSkin::getColor(EGUI_DEFAULT_COLOR color) const { return FallbackSkin->getColor(color); }
void CModernLightSkin::setColor(EGUI_DEFAULT_COLOR which, video::SColor newColor) { FallbackSkin->setColor(which, newColor); }
s32 CModernLightSkin::getSize(EGUI_DEFAULT_SIZE size) const { return FallbackSkin->getSize(size); }
const wchar_t* CModernLightSkin::getDefaultText(EGUI_DEFAULT_TEXT text) const { return FallbackSkin->getDefaultText(text); }
void CModernLightSkin::setDefaultText(EGUI_DEFAULT_TEXT which, const wchar_t* newText) { FallbackSkin->setDefaultText(which, newText); }
void CModernLightSkin::setSize(EGUI_DEFAULT_SIZE which, s32 size) { FallbackSkin->setSize(which, size); }
IGUIFont* CModernLightSkin::getFont(EGUI_DEFAULT_FONT defaultFont) const { return FallbackSkin->getFont(defaultFont); }
void CModernLightSkin::setFont(IGUIFont* font, EGUI_DEFAULT_FONT defaultFont) { FallbackSkin->setFont(font, defaultFont); }
IGUISpriteBank* CModernLightSkin::getSpriteBank() const { return FallbackSkin->getSpriteBank(); }
void CModernLightSkin::setSpriteBank(IGUISpriteBank* bank) { FallbackSkin->setSpriteBank(bank); }
u32 CModernLightSkin::getIcon(EGUI_DEFAULT_ICON icon) const { return FallbackSkin->getIcon(icon); }
void CModernLightSkin::setIcon(EGUI_DEFAULT_ICON icon, u32 index) { FallbackSkin->setIcon(icon, index); }

bool CModernLightSkin::isHovered(IGUIElement* element, const core::rect<s32>& rect, const core::rect<s32>* clip) const {
	if(!element || !element->isEnabled() || !Device)
		return false;
	IGUIEnvironment* env = Device->getGUIEnvironment();
	if(!env)
		return false;
	IGUIElement* hovered = env->getHovered();
	if(!hovered)
		return false;
	// 标签栏的多个页签共用同一个 IGUITabControl 指针，跳过以免同时全部点亮
	if(element->getType() == EGUIET_TAB_CONTROL)
		return false;
	return hovered == element;
}

void CModernLightSkin::drawRoundedBox(const core::rect<s32>& rect, s32 radius, video::SColor fill, video::SColor border, const core::rect<s32>* clip, bool fillBg) const {
	s32 w = rect.getWidth();
	s32 h = rect.getHeight();
	if(w <= 0 || h <= 0)
		return;
	s32 r = std::min(radius, std::min(w / 2, h / 2));
	bool hasBorder = (border.getAlpha() > 0);
	bool hasFill = (fillBg && fill.getAlpha() > 0);
	s32 x1 = rect.UpperLeftCorner.X;
	s32 y1 = rect.UpperLeftCorner.Y;
	s32 x2 = rect.LowerRightCorner.X;
	s32 y2 = rect.LowerRightCorner.Y;

	if(r <= 1) {
		if(hasFill) {
			s32 b = hasBorder ? 1 : 0;
			VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + b, y1 + b, x2 - b, y2 - b), clip);
		}
		if(hasBorder) {
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x1, y1, x2, y1 + 1), clip);
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x1, y2 - 1, x2, y2), clip);
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x1, y1 + 1, x1 + 1, y2 - 1), clip);
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x2 - 1, y1 + 1, x2, y2 - 1), clip);
		}
		return;
	}

	float rf = static_cast<float>(r);
	float inRf = static_cast<float>(r - 1);
	for(s32 i = 0; i < r; ++i) {
		float dy = (rf - 0.5f) - static_cast<float>(i);
		s32 outX = static_cast<s32>(std::floor(rf - std::sqrt(std::max(0.0f, rf * rf - dy * dy)) + 0.5f));
		s32 rowTop = y1 + i;
		s32 rowBot = y2 - 1 - i;

		if(!hasBorder) {
			if(hasFill && x1 + outX < x2 - outX) {
				VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + outX, rowTop, x2 - outX, rowTop + 1), clip);
				if(rowBot != rowTop)
					VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + outX, rowBot, x2 - outX, rowBot + 1), clip);
			}
		} else if(i == 0 || dy >= inRf) {
			if(x1 + outX < x2 - outX) {
				VideoDriver->draw2DRectangle(border, core::rect<s32>(x1 + outX, rowTop, x2 - outX, rowTop + 1), clip);
				if(rowBot != rowTop)
					VideoDriver->draw2DRectangle(border, core::rect<s32>(x1 + outX, rowBot, x2 - outX, rowBot + 1), clip);
			}
		} else {
			s32 inX = static_cast<s32>(std::floor(rf - std::sqrt(std::max(0.0f, inRf * inRf - dy * dy)) + 0.5f));
			if(inX <= outX) inX = outX + 1;
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x1 + outX, rowTop, x1 + inX, rowTop + 1), clip);
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x2 - inX, rowTop, x2 - outX, rowTop + 1), clip);
			if(rowBot != rowTop) {
				VideoDriver->draw2DRectangle(border, core::rect<s32>(x1 + outX, rowBot, x1 + inX, rowBot + 1), clip);
				VideoDriver->draw2DRectangle(border, core::rect<s32>(x2 - inX, rowBot, x2 - outX, rowBot + 1), clip);
			}
			if(hasFill && x1 + inX < x2 - inX) {
				VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + inX, rowTop, x2 - inX, rowTop + 1), clip);
				if(rowBot != rowTop)
					VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + inX, rowBot, x2 - inX, rowBot + 1), clip);
			}
		}
	}

	if(y1 + r < y2 - r) {
		if(hasFill) {
			s32 b = hasBorder ? 1 : 0;
			VideoDriver->draw2DRectangle(fill, core::rect<s32>(x1 + b, y1 + r, x2 - b, y2 - r), clip);
		}
		if(hasBorder) {
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x1, y1 + r, x1 + 1, y2 - r), clip);
			VideoDriver->draw2DRectangle(border, core::rect<s32>(x2 - 1, y1 + r, x2, y2 - r), clip);
		}
	}
}

void CModernLightSkin::drawSoftShadow(const core::rect<s32>& rect, s32 radius, const core::rect<s32>* clip) const {
	for(s32 i = 3; i >= 1; --i) {
		core::rect<s32> sr(
			rect.UpperLeftCorner.X - i,
			rect.UpperLeftCorner.Y - i + 2,
			rect.LowerRightCorner.X + i,
			rect.LowerRightCorner.Y + i + 2);
		u32 alpha = static_cast<u32>(36 - i * 8);
		drawRoundedBox(sr, radius + i, video::SColor(alpha, 2, 6, 16), video::SColor(0, 0, 0, 0), clip, true);
	}
}

void CModernLightSkin::draw3DButtonPaneStandard(IGUIElement* element, const core::rect<s32>& rect, const core::rect<s32>* clip) {
	bool hov = isHovered(element, rect, clip);
	if(element && element->getType() == EGUIET_SCROLL_BAR) {
		core::rect<s32> thumb = rect;
		s32 pad = 2;
		if(rect.getWidth() > rect.getHeight()) {
			thumb.UpperLeftCorner.Y += pad;
			thumb.LowerRightCorner.Y -= pad;
		} else {
			thumb.UpperLeftCorner.X += pad;
			thumb.LowerRightCorner.X -= pad;
		}
		s32 rad = std::min(thumb.getWidth(), thumb.getHeight()) / 2;
		video::SColor col = hov ? video::SColor(235, 100, 116, 139) : video::SColor(185, 71, 85, 105);
		drawRoundedBox(thumb, rad, col, video::SColor(0, 0, 0, 0), clip, true);
		return;
	}
	if(element && element->isSubElement() && element->getParent()) {
		auto ptype = element->getParent()->getType();
		if(ptype == EGUIET_SCROLL_BAR) {
			if(hov) {
				core::rect<s32> r = rect;
				r.UpperLeftCorner.X += 1; r.UpperLeftCorner.Y += 1;
				r.LowerRightCorner.X -= 1; r.LowerRightCorner.Y -= 1;
				drawRoundedBox(r, 4, video::SColor(180, 51, 65, 85), video::SColor(0, 0, 0, 0), clip, true);
			}
			return;
		}
		if(ptype == EGUIET_COMBO_BOX) {
			core::rect<s32> r = rect;
			r.UpperLeftCorner.Y += 1; r.LowerRightCorner.Y -= 1; r.LowerRightCorner.X -= 1;
			video::SColor bg = hov ? video::SColor(235, 36, 52, 77) : video::SColor(0, 0, 0, 0);
			drawRoundedBox(r, 5, bg, video::SColor(0, 0, 0, 0), clip, hov);
			return;
		}
		if(ptype == EGUIET_WINDOW) {
			if(hov) {
				drawRoundedBox(rect, 5, video::SColor(235, 127, 29, 29), video::SColor(255, 248, 113, 113), clip, true);
			}
			return;
		}
	}

	core::rect<s32> r = rect;
	if(r.getWidth() <= 1 || r.getHeight() <= 1)
		return;
	if(r.getWidth() > 26 && r.getHeight() > 16) {
		r.UpperLeftCorner.X += 1;
		r.UpperLeftCorner.Y += 1;
		r.LowerRightCorner.X -= 1;
		r.LowerRightCorner.Y -= 1;
	}
	s32 rad = std::min<s32>(7, r.getHeight() / 3);
	if(rad < 4) rad = 4;

	if(element && !element->isEnabled()) {
		drawRoundedBox(r, rad, video::SColor(175, 26, 33, 46), video::SColor(135, 51, 65, 85), clip, true);
		return;
	}
	core::rect<s32> sh = r;
	sh.UpperLeftCorner.Y += 1;
	sh.LowerRightCorner.Y += 1;
	drawRoundedBox(sh, rad, video::SColor(45, 2, 6, 16), video::SColor(0, 0, 0, 0), clip, true);

	s32 elemId = element ? element->getID() : -1;
	if(elemId >= 240 && elemId <= 247) {
		video::SColor accent(255, 148, 163, 184);
		video::SColor bgNorm(244, 24, 32, 46);
		video::SColor bgHov(252, 40, 52, 74);
		switch(elemId) {
		case 240: // 发动
			accent = video::SColor(255, 245, 158, 11);
			bgNorm = video::SColor(244, 48, 36, 18);
			bgHov  = video::SColor(252, 82, 56, 18);
			break;
		case 241: // 通常召唤
			accent = video::SColor(255, 56, 189, 248);
			bgNorm = video::SColor(244, 18, 38, 56);
			bgHov  = video::SColor(252, 22, 62, 92);
			break;
		case 242: // 特殊召唤
			accent = video::SColor(255, 129, 140, 248);
			bgNorm = video::SColor(244, 28, 30, 60);
			bgHov  = video::SColor(252, 46, 48, 98);
			break;
		case 243: // 盖放怪兽
		case 244: // 盖放魔陷
			accent = video::SColor(255, 52, 211, 153);
			bgNorm = video::SColor(244, 16, 42, 36);
			bgHov  = video::SColor(252, 22, 68, 56);
			break;
		case 245: // 变更表示形式
			accent = video::SColor(255, 192, 132, 252);
			bgNorm = video::SColor(244, 38, 26, 56);
			bgHov  = video::SColor(252, 62, 38, 92);
			break;
		case 246: // 攻击宣言
			accent = video::SColor(255, 248, 113, 113);
			bgNorm = video::SColor(244, 54, 22, 26);
			bgHov  = video::SColor(252, 92, 30, 34);
			break;
		}
		drawRoundedBox(r, rad, hov ? bgHov : bgNorm, accent, clip, true);
		core::rect<s32> inner(r.UpperLeftCorner.X + 1, r.UpperLeftCorner.Y + 1, r.LowerRightCorner.X - 1, r.LowerRightCorner.Y - 1);
		drawRoundedBox(inner, std::max<s32>(2, rad - 1), video::SColor(0, 0, 0, 0), video::SColor(hov ? 220 : 150, accent.getRed(), accent.getGreen(), accent.getBlue()), clip, false);
		return;
	}

	auto drawGoldHoverRims = [&](const core::rect<s32>& box, s32 br) {
		core::rect<s32> halo(box.UpperLeftCorner.X - 2, box.UpperLeftCorner.Y - 2,
			box.LowerRightCorner.X + 2, box.LowerRightCorner.Y + 2);
		core::rect<s32> rim(box.UpperLeftCorner.X - 1, box.UpperLeftCorner.Y - 1,
			box.LowerRightCorner.X + 1, box.LowerRightCorner.Y + 1);
		drawRoundedBox(halo, br + 2, video::SColor(0, 0, 0, 0), video::SColor(135, 250, 216, 89), clip, false);
		drawRoundedBox(rim, br + 1, video::SColor(0, 0, 0, 0), video::SColor(255, 254, 232, 118), clip, false);
	};

	auto isQueryAmber = [&]() -> bool {
		if(!::ygo::mainGame)
			return false;
		const auto msg = ::ygo::mainGame->dInfo.curMsg;
		if(msg == MSG_SELECT_EFFECTYN)
			return true;
		if(msg == MSG_SELECT_CHAIN)
			return !::ygo::mainGame->dField.activatable_cards.empty();
		const wchar_t* qtxt = ::ygo::mainGame->stQMessage ? ::ygo::mainGame->stQMessage->getText() : nullptr;
		if(qtxt && std::wcsstr(qtxt, L"发动") && !std::wcsstr(qtxt, L"没有可以发动"))
			return true;
		return false;
	};

	// 统一决斗系统弹窗按钮样式（与选卡网格、猜拳弹窗同色系 + 悬停亮金发光）
	if(elemId == BUTTON_MSG_OK || elemId == BUTTON_OPTION_OK || elemId == BUTTON_ANNUMBER_OK || elemId == BUTTON_ANCARD_OK
		|| (elemId == BUTTON_YES && isQueryAmber())) {
		// 琥珀金主操作按钮（重要确认：诱发发动/连锁询问「是」、各类「确定」）
		video::SColor fill = hov ? video::SColor(252, 176, 130, 34) : video::SColor(246, 146, 106, 24);
		video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(242, 245, 200, 56);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov)
			drawGoldHoverRims(r, rad);
		return;
	}
	if(elemId == BUTTON_FIRST || elemId == BUTTON_YES) {
		// 蓝青主操作按钮（先攻、普通确认「是」）
		video::SColor fill = hov ? video::SColor(252, 32, 98, 156) : video::SColor(246, 22, 76, 126);
		video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(225, 56, 189, 248);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov)
			drawGoldHoverRims(r, rad);
		return;
	}
	if(elemId == BUTTON_SURRENDER_YES) {
		// 绯红高危按钮（确认投降）
		video::SColor fill = hov ? video::SColor(252, 148, 42, 70) : video::SColor(246, 118, 32, 56);
		video::SColor bd = hov ? video::SColor(255, 253, 164, 175) : video::SColor(240, 244, 114, 132);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov) {
			core::rect<s32> halo(r.UpperLeftCorner.X - 2, r.UpperLeftCorner.Y - 2, r.LowerRightCorner.X + 2, r.LowerRightCorner.Y + 2);
			drawRoundedBox(halo, rad + 2, video::SColor(0, 0, 0, 0), video::SColor(130, 244, 114, 132), clip, false);
		}
		return;
	}
	if(elemId == BUTTON_SECOND || elemId == BUTTON_NO || elemId == BUTTON_SURRENDER_NO
		|| elemId == BUTTON_OPTION_PREV || elemId == BUTTON_OPTION_NEXT) {
		// 次要中性按钮（后攻、否、翻页）
		video::SColor fill = hov ? video::SColor(252, 32, 48, 76) : video::SColor(244, 22, 33, 52);
		video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(185, 86, 116, 156);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov)
			drawGoldHoverRims(r, rad);
		return;
	}
	if(elemId >= BUTTON_OPTION_0 && elemId <= BUTTON_OPTION_4) {
		// 效果选项行按钮：深蓝框 + 悬停亮金 + 空间充足时左侧序号角标
		video::SColor fill = hov ? video::SColor(252, 28, 43, 70) : video::SColor(244, 19, 29, 48);
		video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(168, 56, 168, 232);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov)
			drawGoldHoverRims(r, rad);
		IGUIFont* fnt = getFont(EGDF_BUTTON);
		if(fnt && element && r.getHeight() >= 18) {
			const s32 chipSz = std::max<s32>(16, std::min<s32>(r.getHeight() - 8, 26));
			const s32 chipPad = std::max<s32>(6, chipSz / 3);
			const wchar_t* optTxt = element->getText();
			const s32 txtW = (optTxt && optTxt[0]) ? static_cast<s32>(fnt->getDimension(optTxt).Width) : 0;
			if(txtW + (chipSz + chipPad * 2) * 2 <= r.getWidth()) {
				const s32 cy = (r.UpperLeftCorner.Y + r.LowerRightCorner.Y) / 2;
				core::rect<s32> chipRc(r.UpperLeftCorner.X + chipPad, cy - chipSz / 2,
					r.UpperLeftCorner.X + chipPad + chipSz, cy + chipSz / 2);
				video::SColor cFill = hov ? video::SColor(248, 245, 196, 36) : video::SColor(210, 20, 76, 124);
				video::SColor cBd = hov ? video::SColor(255, 255, 250, 220) : video::SColor(200, 56, 189, 248);
				video::SColor cTxt = hov ? video::SColor(255, 15, 23, 42) : video::SColor(255, 186, 230, 253);
				drawRoundedBox(chipRc, 4, cFill, cBd, clip, true);
				s32 scrollOff = (::ygo::mainGame && ::ygo::mainGame->scrOption && ::ygo::mainGame->scrOption->isVisible())
					? ::ygo::mainGame->scrOption->getPos() : 0;
				wchar_t idxBuf[16];
				std::swprintf(idxBuf, 16, L"%d", (elemId - BUTTON_OPTION_0) + 1 + scrollOff);
				fnt->draw(idxBuf, chipRc, cTxt, true, true, clip);
			}
		}
		return;
	}
	if((elemId >= BUTTON_POS_AU && elemId <= BUTTON_POS_DD)
		|| (elemId >= BUTTON_ANNUMBER_1 && elemId <= BUTTON_ANNUMBER_12)) {
		// 表示形式与宣言数字格：深蓝边框 + 悬停亮金
		video::SColor fill = hov ? video::SColor(252, 28, 43, 70) : video::SColor(244, 19, 29, 48);
		video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(168, 56, 168, 232);
		drawRoundedBox(r, rad, fill, bd, clip, true);
		if(hov)
			drawGoldHoverRims(r, rad);
		return;
	}

	if(hov) {
		drawRoundedBox(r, rad, video::SColor(250, 30, 56, 92), video::SColor(255, 10, 132, 255), clip, true);
	} else {
		drawRoundedBox(r, rad, video::SColor(242, 35, 45, 63), video::SColor(210, 64, 79, 104), clip, true);
	}
}

void CModernLightSkin::draw3DButtonPanePressed(IGUIElement* element, const core::rect<s32>& rect, const core::rect<s32>* clip) {
	if(element && element->getType() == EGUIET_SCROLL_BAR) {
		s32 rad = std::min(rect.getWidth(), rect.getHeight()) / 2;
		drawRoundedBox(rect, rad, video::SColor(245, 148, 163, 184), video::SColor(0, 0, 0, 0), clip, true);
		return;
	}
	core::rect<s32> r = rect;
	if(r.getWidth() <= 1 || r.getHeight() <= 1)
		return;
	if(r.getWidth() > 26 && r.getHeight() > 16) {
		r.UpperLeftCorner.X += 1;
		r.UpperLeftCorner.Y += 1;
		r.LowerRightCorner.X -= 1;
		r.LowerRightCorner.Y -= 1;
	}
	s32 rad = std::min<s32>(7, r.getHeight() / 3);
	if(rad < 4) rad = 4;
	s32 elemId = element ? element->getID() : -1;
	if(elemId >= BUTTON_ANNUMBER_1 && elemId <= BUTTON_ANNUMBER_12) {
		drawRoundedBox(r, rad, video::SColor(248, 120, 88, 22), video::SColor(255, 254, 224, 92), clip, true);
		core::rect<s32> halo(r.UpperLeftCorner.X - 1, r.UpperLeftCorner.Y - 1, r.LowerRightCorner.X + 1, r.LowerRightCorner.Y + 1);
		drawRoundedBox(halo, rad + 1, video::SColor(0, 0, 0, 0), video::SColor(180, 250, 204, 21), clip, false);
		return;
	}
	if(elemId == BUTTON_SURRENDER_YES) {
		drawRoundedBox(r, rad, video::SColor(255, 158, 36, 66), video::SColor(255, 253, 164, 175), clip, true);
		return;
	}
	drawRoundedBox(r, rad, video::SColor(255, 10, 102, 204), video::SColor(255, 56, 189, 248), clip, true);
}

void CModernLightSkin::draw3DSunkenPane(IGUIElement* element, video::SColor bgcolor, bool flat, bool fillBackGround, const core::rect<s32>& rect, const core::rect<s32>* clip) {
	bool hov = isHovered(element, rect, clip);
	bool focused = (element && Device && Device->getGUIEnvironment() && Device->getGUIEnvironment()->hasFocus(element));
	if(element && element->getType() == EGUIET_CHECK_BOX) {
		bool checked = static_cast<IGUICheckBox*>(element)->isChecked();
		s32 elemId = element->getID();
		if(elemId == CHECK_ATTRIBUTE || elemId == CHECK_RACE) {
			if(checked) {
				video::SColor fill = hov ? video::SColor(255, 245, 196, 36) : video::SColor(250, 218, 168, 28);
				video::SColor bd = video::SColor(255, 254, 240, 138);
				drawRoundedBox(rect, 5, fill, bd, clip, true);
			} else {
				video::SColor bd = hov ? video::SColor(255, 254, 232, 118) : video::SColor(195, 56, 168, 232);
				drawRoundedBox(rect, 5, video::SColor(246, 16, 24, 39), bd, clip, true);
			}
			return;
		}
		if(checked) {
			video::SColor blue = hov ? video::SColor(255, 48, 154, 255) : video::SColor(255, 10, 132, 255);
			drawRoundedBox(rect, 5, blue, blue, clip, true);
		} else {
			video::SColor bd = hov ? video::SColor(255, 10, 132, 255) : video::SColor(220, 82, 98, 122);
			drawRoundedBox(rect, 5, video::SColor(245, 17, 23, 35), bd, clip, true);
		}
		return;
	}
	if(element && element->getType() == EGUIET_STATIC_TEXT) {
		if(::ygo::mainGame && element == ::ygo::mainGame->stACMessage) {
			const float uiScale = std::min(::ygo::mainGame->xScale, ::ygo::mainGame->yScale);
			const s32 rad = std::min<s32>(11, std::max<s32>(7, static_cast<s32>(9.0f * uiScale + 0.5f)));
			drawSoftShadow(rect, rad, clip);
			drawRoundedBox(rect, rad, video::SColor(246, 15, 22, 36), video::SColor(195, 56, 160, 224), clip, true);
			const s32 inset = std::max<s32>(5, rad - 1);
			const s32 accentH = std::max<s32>(2, static_cast<s32>(2.5f * uiScale + 0.5f));
			if(rect.getWidth() > inset * 2 + 4 && rect.getHeight() > accentH + 6) {
				VideoDriver->draw2DRectangle(video::SColor(235, 56, 189, 248),
					core::rect<s32>(rect.UpperLeftCorner.X + inset, rect.UpperLeftCorner.Y + 1,
						rect.LowerRightCorner.X - inset, rect.UpperLeftCorner.Y + 1 + accentH), clip);
			}
			return;
		}
		bool isCardName = (::ygo::mainGame && element == ::ygo::mainGame->stName);
		bool drawPillFill = fillBackGround || (rect.getHeight() < 80);
		video::SColor bg = isCardName
			? video::SColor(238, 30, 41, 59)
			: (drawPillFill ? video::SColor(220, 32, 43, 61) : video::SColor(0, 0, 0, 0));
		video::SColor bd = isCardName
			? video::SColor(180, 64, 82, 110)
			: (drawPillFill ? video::SColor(0, 0, 0, 0) : video::SColor(180, 56, 72, 98));
		drawRoundedBox(rect, drawPillFill ? 7 : 10, bg, bd, clip, drawPillFill);

		if(isCardName && ::ygo::mainGame->showingcode != 0) {
			const auto& datas = ::ygo::dataManager.GetDataTable();
			auto cit = datas.find(::ygo::mainGame->showingcode);
			if(cit != datas.end()) {
				unsigned int ctype = cit->second.type;
				video::SColor accent = getCardTypeAccentColor(ctype);
				s32 barW = std::max<s32>(3, rect.getHeight() / 8);
				s32 padV = std::max<s32>(4, rect.getHeight() / 6);
				s32 barX = rect.UpperLeftCorner.X + std::max<s32>(4, barW);
				s32 topY = rect.UpperLeftCorner.Y + padV;
				s32 botY = rect.LowerRightCorner.Y - padV;
				if(botY > topY + 2) {
					if(ctype & TYPE_PENDULUM) {
						s32 midY = (topY + botY) / 2;
						VideoDriver->draw2DRectangle(accent, core::rect<s32>(barX, topY, barX + barW, midY), clip);
						VideoDriver->draw2DRectangle(video::SColor(255, 20, 184, 166), core::rect<s32>(barX, midY, barX + barW, botY), clip);
					} else {
						drawRoundedBox(core::rect<s32>(barX, topY, barX + barW, botY), barW / 2, accent, accent, clip, true);
					}
				}
			}
		}
		return;
	}
	video::SColor fill = (element && !element->isEnabled())
		? video::SColor(190, 20, 27, 40)
		: video::SColor(248, 15, 21, 33);
	video::SColor border = focused
		? video::SColor(255, 10, 132, 255)
		: (hov ? video::SColor(235, 100, 116, 139) : video::SColor(200, 56, 70, 94));
	drawRoundedBox(rect, 6, fill, border, clip, fillBackGround);
}

core::rect<s32> CModernLightSkin::draw3DWindowBackground(IGUIElement* element, bool drawTitleBar, video::SColor titleBarColor, const core::rect<s32>& rect, const core::rect<s32>* clip, core::rect<s32>* checkClientArea) {
	enum class DuelPopupTone { None, Cyan, Amber, Rose };
	DuelPopupTone tone = DuelPopupTone::None;
	const wchar_t* badgeTxt = nullptr;
	if(element && ::ygo::mainGame) {
		auto* mg = ::ygo::mainGame;
		if(element == mg->wFTSelect) {
			tone = DuelPopupTone::Cyan; badgeTxt = L"顺序";
		} else if(element == mg->wSurrender) {
			tone = DuelPopupTone::Rose; badgeTxt = L"投降";
		} else if(element == mg->wQuery) {
			const auto msg = mg->dInfo.curMsg;
			const wchar_t* qtxt = mg->stQMessage ? mg->stQMessage->getText() : nullptr;
			if(msg == MSG_SELECT_EFFECTYN) {
				tone = DuelPopupTone::Amber; badgeTxt = L"发动";
			} else if(msg == MSG_SELECT_CHAIN) {
				if(mg->dField.activatable_cards.empty()) {
					tone = DuelPopupTone::Cyan; badgeTxt = L"确认";
				} else if(qtxt && (std::wcsstr(qtxt, L"诱发") || std::wcsstr(qtxt, L"誘発") || std::wcsstr(qtxt, L"trigger"))) {
					tone = DuelPopupTone::Amber; badgeTxt = L"发动";
				} else {
					tone = DuelPopupTone::Amber; badgeTxt = L"连锁";
				}
			} else if(qtxt && std::wcsstr(qtxt, L"发动") && !std::wcsstr(qtxt, L"没有可以发动")) {
				tone = DuelPopupTone::Amber; badgeTxt = L"发动";
			} else {
				tone = DuelPopupTone::Cyan; badgeTxt = L"确认";
			}
		} else if(element == mg->wOptions) {
			tone = DuelPopupTone::Cyan; badgeTxt = L"选项";
		} else if(element == mg->wMessage) {
			tone = DuelPopupTone::Cyan; badgeTxt = L"提示";
		} else if(element == mg->wPosSelect) {
			tone = DuelPopupTone::Cyan; badgeTxt = L"表示";
		} else if(element == mg->wANAttribute || element == mg->wANNumber
			|| element == mg->wANRace || element == mg->wANCard) {
			tone = DuelPopupTone::Cyan; badgeTxt = L"宣言";
		}
	}

	if(tone != DuelPopupTone::None && ::ygo::mainGame) {
		const float uiScale = std::min(::ygo::mainGame->xScale, ::ygo::mainGame->yScale);
		const s32 panelRad = std::min<s32>(12, std::max<s32>(8, static_cast<s32>(10.0f * uiScale + 0.5f)));
		const s32 barH = std::max<s32>(getSize(EGDS_WINDOW_BUTTON_WIDTH) + 12, static_cast<s32>(32.0f * uiScale + 0.5f));
		if(checkClientArea) {
			*checkClientArea = rect;
			checkClientArea->UpperLeftCorner.X += 1;
			checkClientArea->LowerRightCorner.X -= 1;
			checkClientArea->LowerRightCorner.Y -= 1;
			checkClientArea->UpperLeftCorner.Y += drawTitleBar ? (barH + 1) : 1;
			return *checkClientArea;
		}

		video::SColor frameBd(195, 56, 160, 224);
		video::SColor accentCol(235, 56, 189, 248);
		video::SColor badgeFill(242, 20, 76, 124);
		video::SColor badgeBd(245, 56, 189, 248);
		video::SColor badgeTxtCol(255, 240, 249, 255);
		if(tone == DuelPopupTone::Amber) {
			frameBd     = video::SColor(208, 245, 196, 68);
			accentCol   = video::SColor(238, 250, 204, 21);
			badgeFill   = video::SColor(242, 112, 78, 16);
			badgeBd     = video::SColor(245, 250, 204, 21);
			badgeTxtCol = video::SColor(255, 254, 249, 195);
		} else if(tone == DuelPopupTone::Rose) {
			frameBd     = video::SColor(208, 244, 114, 132);
			accentCol   = video::SColor(235, 244, 114, 132);
			badgeFill   = video::SColor(242, 118, 32, 56);
			badgeBd     = video::SColor(245, 244, 114, 132);
			badgeTxtCol = video::SColor(255, 255, 236, 241);
		}

		drawSoftShadow(rect, panelRad, clip);
		drawRoundedBox(rect, panelRad, video::SColor(246, 15, 22, 36), video::SColor(0, 0, 0, 0), clip, true);

		// 展开/收起动画中只画简洁外壳，避免徽章与标题栏内容被挤压变形
		if(rect.getWidth() < std::max<s32>(88, static_cast<s32>(110.0f * uiScale + 0.5f))
			|| rect.getHeight() < barH + 10) {
			drawRoundedBox(rect, panelRad, video::SColor(0, 0, 0, 0), frameBd, clip, false);
			return core::rect<s32>(0, 0, 0, 0);
		}

		core::rect<s32> titleRect(rect.UpperLeftCorner.X, rect.UpperLeftCorner.Y, rect.LowerRightCorner.X, rect.UpperLeftCorner.Y + barH);
		if(drawTitleBar) {
			// 标题栏底色（顶部圆角 + 底部直角）
			core::rect<s32> hdrRc(rect.UpperLeftCorner.X + 1, rect.UpperLeftCorner.Y + 1,
				rect.LowerRightCorner.X - 1, rect.UpperLeftCorner.Y + barH);
			drawRoundedBox(hdrRc, std::max<s32>(2, panelRad - 1), video::SColor(250, 21, 31, 50), video::SColor(0, 0, 0, 0), clip, true);
			if(hdrRc.getHeight() > panelRad) {
				VideoDriver->draw2DRectangle(video::SColor(250, 21, 31, 50),
					core::rect<s32>(hdrRc.UpperLeftCorner.X, hdrRc.LowerRightCorner.Y - panelRad,
						hdrRc.LowerRightCorner.X, hdrRc.LowerRightCorner.Y), clip);
			}

			// 顶部 2.5px 语义强调条 + 标题栏底部分割线
			const s32 accentInset = std::max<s32>(4, panelRad - 1);
			const s32 accentH = std::max<s32>(2, static_cast<s32>(2.5f * uiScale + 0.5f));
			if(rect.getWidth() > accentInset * 2 + 4) {
				VideoDriver->draw2DRectangle(accentCol,
					core::rect<s32>(rect.UpperLeftCorner.X + accentInset, rect.UpperLeftCorner.Y + 1,
						rect.LowerRightCorner.X - accentInset, rect.UpperLeftCorner.Y + 1 + accentH), clip);
			}
			VideoDriver->draw2DRectangle(video::SColor(84, 86, 112, 148),
				core::rect<s32>(rect.UpperLeftCorner.X + 1, rect.UpperLeftCorner.Y + barH,
					rect.LowerRightCorner.X - 1, rect.UpperLeftCorner.Y + barH + 1), clip);

			// 左侧语义胶囊徽章
			const s32 padX = std::max<s32>(10, static_cast<s32>(12.0f * uiScale + 0.5f));
			const s32 hCy = (rect.UpperLeftCorner.Y + accentH + 1 + rect.UpperLeftCorner.Y + barH) / 2;
			s32 titleStartX = rect.UpperLeftCorner.X + padX;
			IGUIFont* fnt = getFont(EGDF_WINDOW);
			if(badgeTxt && badgeTxt[0]) {
				const s32 pw = fnt
					? (static_cast<s32>(fnt->getDimension(badgeTxt).Width) + std::max<s32>(12, static_cast<s32>(14.0f * uiScale + 0.5f)))
					: static_cast<s32>(42.0f * uiScale + 0.5f);
				const s32 ph = std::max<s32>(18, barH - std::max<s32>(10, static_cast<s32>(10.0f * uiScale + 0.5f)));
				core::rect<s32> badgeRc(titleStartX, hCy - ph / 2, titleStartX + pw, hCy + ph / 2);
				drawRoundedBox(badgeRc, 5, badgeFill, badgeBd, clip, true);
				if(fnt)
					fnt->draw(badgeTxt, badgeRc, badgeTxtCol, true, true, clip);
				titleStartX = badgeRc.LowerRightCorner.X + std::max<s32>(7, static_cast<s32>(9.0f * uiScale + 0.5f));
			}

			// 补偿 CGUIWindow::draw() 内部叠加的 EGDS_TITLEBARTEXT_DISTANCE_X/Y，让标题紧贴徽章居中对齐
			const s32 distX = getSize(EGDS_TITLEBARTEXT_DISTANCE_X);
			const s32 distY = getSize(EGDS_TITLEBARTEXT_DISTANCE_Y);
			titleRect.UpperLeftCorner.X = titleStartX - distX;
			titleRect.UpperLeftCorner.Y = rect.UpperLeftCorner.Y + accentH + 1 - distY;
			titleRect.LowerRightCorner.X = rect.LowerRightCorner.X - padX;
			titleRect.LowerRightCorner.Y = rect.UpperLeftCorner.Y + barH;
		}

		// 最后绘制外框圆角描边，确保四角清晰锐利
		drawRoundedBox(rect, panelRad, video::SColor(0, 0, 0, 0), frameBd, clip, false);
		return titleRect;
	}

	s32 barH = getSize(EGDS_WINDOW_BUTTON_WIDTH) + 8;
	if(checkClientArea) {
		*checkClientArea = rect;
		checkClientArea->UpperLeftCorner.X += 1;
		checkClientArea->LowerRightCorner.X -= 1;
		checkClientArea->LowerRightCorner.Y -= 1;
		if(drawTitleBar)
			checkClientArea->UpperLeftCorner.Y += barH + 1;
		else
			checkClientArea->UpperLeftCorner.Y += 1;
		return *checkClientArea;
	}
	drawSoftShadow(rect, 10, clip);
	drawRoundedBox(rect, 10, video::SColor(238, 24, 32, 46), video::SColor(210, 56, 70, 94), clip, true);
	core::rect<s32> titleRect = rect;
	if(drawTitleBar) {
		VideoDriver->draw2DRectangle(video::SColor(180, 51, 65, 85), core::rect<s32>(rect.UpperLeftCorner.X + 10, rect.UpperLeftCorner.Y + barH, rect.LowerRightCorner.X - 10, rect.UpperLeftCorner.Y + barH + 1), clip);
		titleRect.UpperLeftCorner.X += 10;
		titleRect.UpperLeftCorner.Y += 2;
		titleRect.LowerRightCorner.X -= 6;
		titleRect.LowerRightCorner.Y = rect.UpperLeftCorner.Y + barH;
	}
	return titleRect;
}

void CModernLightSkin::draw3DMenuPane(IGUIElement* element, const core::rect<s32>& rect, const core::rect<s32>* clip) {
	drawSoftShadow(rect, 8, clip);
	drawRoundedBox(rect, 8, video::SColor(250, 26, 35, 50), video::SColor(220, 64, 79, 104), clip, true);
}

void CModernLightSkin::draw3DToolBar(IGUIElement* element, const core::rect<s32>& rect, const core::rect<s32>* clip) {
	drawRoundedBox(rect, 8, video::SColor(238, 24, 32, 46), video::SColor(200, 56, 70, 94), clip, true);
}

void CModernLightSkin::draw3DTabBody(IGUIElement* element, bool border, bool background, const core::rect<s32>& rect, const core::rect<s32>* clip, s32 tabHeight, gui::EGUI_ALIGNMENT alignment) {
	core::rect<s32> body = rect;
	if(tabHeight == -1)
		tabHeight = getSize(EGDS_BUTTON_HEIGHT);
	if(alignment == EGUIA_UPPERLEFT)
		body.UpperLeftCorner.Y += tabHeight + 2;
	else
		body.LowerRightCorner.Y -= tabHeight + 2;
	drawSoftShadow(body, 10, clip);
	drawRoundedBox(body, 10, video::SColor(242, 20, 27, 40), border ? video::SColor(215, 58, 74, 100) : video::SColor(0, 0, 0, 0), clip, background);

	if(::ygo::mainGame && element == ::ygo::mainGame->wInfos
		&& ::ygo::mainGame->wInfos->getActiveTab() == 0
		&& ::ygo::mainGame->showingcode != 0
		&& ::ygo::mainGame->stText && ::ygo::mainGame->stText->isVisible()) {
		core::rect<s32> txtAbs = ::ygo::mainGame->stText->getAbsolutePosition();
		s32 padX = std::max<s32>(10, txtAbs.UpperLeftCorner.X - body.UpperLeftCorner.X);
		s32 halfGap = std::max<s32>(5, padX * 35 / 100);
		s32 divY = txtAbs.UpperLeftCorner.Y - halfGap;
		if(divY > body.UpperLeftCorner.Y + 20 && divY < body.LowerRightCorner.Y - 20) {
			VideoDriver->draw2DRectangle(
				video::SColor(72, 148, 163, 184),
				core::rect<s32>(body.UpperLeftCorner.X + padX, divY, body.LowerRightCorner.X - padX, divY + 1),
				clip);
		}
	}
}

void CModernLightSkin::draw3DTabButton(IGUIElement* element, bool active, const core::rect<s32>& rect, const core::rect<s32>* clip, EGUI_ALIGNMENT alignment) {
	bool hov = isHovered(element, rect, clip);
	core::rect<s32> r = rect;
	r.UpperLeftCorner.X += 2;
	r.LowerRightCorner.X -= 2;
	r.UpperLeftCorner.Y += 2;
	r.LowerRightCorner.Y -= 3;
	if(active) {
		core::rect<s32> sh = r;
		sh.UpperLeftCorner.Y += 1; sh.LowerRightCorner.Y += 1;
		drawRoundedBox(sh, 6, video::SColor(40, 2, 6, 16), video::SColor(0, 0, 0, 0), clip, true);
		drawRoundedBox(r, 6, video::SColor(250, 32, 43, 62), video::SColor(215, 68, 86, 114), clip, true);
		s32 padX = std::max<s32>(8, r.getWidth() / 4);
		if(r.UpperLeftCorner.X + padX < r.LowerRightCorner.X - padX) {
			s32 barY = (alignment == EGUIA_UPPERLEFT) ? (r.LowerRightCorner.Y - 3) : (r.UpperLeftCorner.Y + 1);
			VideoDriver->draw2DRectangle(video::SColor(255, 56, 189, 248), core::rect<s32>(r.UpperLeftCorner.X + padX, barY, r.LowerRightCorner.X - padX, barY + 2), clip);
		}
	} else {
		video::SColor bg = hov ? video::SColor(220, 28, 38, 56) : video::SColor(140, 18, 24, 36);
		drawRoundedBox(r, 6, bg, video::SColor(0, 0, 0, 0), clip, true);
	}
}

void CModernLightSkin::drawIcon(IGUIElement* element, EGUI_DEFAULT_ICON icon, const core::position2di position, u32 starttime, u32 currenttime, bool loop, const core::rect<s32>* clip) {
	if(icon == EGDI_CHECK_BOX_CHECKED) {
		if(clip && !clip->isPointInside(position))
			return;
		s32 s = getSize(EGDS_CHECK_BOX_WIDTH) / 4;
		if(s < 3) s = 3;
		core::position2di p1(position.X - s, position.Y);
		core::position2di p2(position.X - s / 3, position.Y + s - 1);
		core::position2di p3(position.X + s + 1, position.Y - s + 1);
		video::SColor white(255, 255, 255, 255);
		VideoDriver->draw2DLine(p1, p2, white);
		VideoDriver->draw2DLine(p2, p3, white);
		VideoDriver->draw2DLine(core::position2di(p1.X, p1.Y - 1), core::position2di(p2.X, p2.Y - 1), white);
		VideoDriver->draw2DLine(core::position2di(p2.X, p2.Y - 1), core::position2di(p3.X, p3.Y - 1), white);
		return;
	}
	FallbackSkin->drawIcon(element, icon, position, starttime, currenttime, loop, clip);
}

void CModernLightSkin::draw2DRectangle(IGUIElement* element, const video::SColor& color, const core::rect<s32>& pos, const core::rect<s32>* clip) {
	if(element && element->getType() == EGUIET_STATIC_TEXT) {
		drawSoftShadow(pos, 10, clip);
		drawRoundedBox(pos, 8, video::SColor(244, 22, 30, 46), video::SColor(220, 71, 85, 105), clip, true);
		return;
	}
	if(element && element->getType() == EGUIET_SCROLL_BAR) {
		s32 trackRad = std::min<s32>(10, std::max<s32>(3, std::min(pos.getWidth(), pos.getHeight()) / 3));
		drawRoundedBox(pos, trackRad, video::SColor(145, 26, 39, 60), video::SColor(125, 76, 104, 142), clip, true);
		return;
	}
	VideoDriver->draw2DRectangle(color, pos, clip);
}

}
}
