#pragma once
#include "pch.h"
#include "Files/GroupJSONFiles.h"
#include "UI/LoggerWidget.hpp"

class Drawing
{
private:
	inline static LPCSTR lpWindowName = "Skullgirls Palette Editor - DLL";
	inline static ImVec2 vWindowSize = { 580, 850 };
	inline static ImVec2 vFileDialogSize = { 768, 256 };
	inline static ImGuiWindowFlags WindowFlags = ImGuiWindowFlags_MenuBar;
	inline static bool bDrawAll = true;
	inline static bool bDrawAboutWindow = false;
	inline static bool bDrawSimpleColorEdit = false;
	// Off by default: players keep the keyboard for the game while the editor is open.
	inline static int keyboardNavigation = -1; // -1 until read from settings
#ifdef _DEBUG
	inline static bool bDrawDevWindow = true;
	inline static bool bDrawConsole = true;
#else
	inline static bool bDrawDevWindow = false;
	inline static bool bDrawConsole = false;
#endif
	inline static LPDIRECT3DDEVICE9 pD3DDevice = nullptr;;

	inline static bool bUseColorPickerMode = false;
	inline static int m_ActiveColorIndex = 1;
private:
	inline static std::vector<ImU32> s_ClipboardColors;
	//Our draw functions, for understanding and editing
	static void DrawMenuBar();
	static void DrawAboutWindow();
	static void DrawFileDialog();
	static void DrawColorPickerWindow();

	static void DrawPaletteTabItem(); //Below Palette Tab Item Stuff ↓

	static void DrawPlayableCharactersComboBox();
	static void DrawCharacterPaletteNumSlider();
	static void DrawCharacterOptions();
	static void DrawCharacterColors();
    static void DrawPaletteWideColors();
    static void DrawSpritePreviewWindow();
	static void DrawColorButton(int index, ImU32 colorU32);
	static void ProcessColorChange(int index, const ImVec4& colorVec);

	static void DrawAutoLoadPaletteTabItem();
	static void DrawOptionsTabItem();
	static void CopyGroupColors(const ColorGroup& group);
	static void PasteGroupColors(const ColorGroup& group);
public:
	static void Draw();

	class Developer {
	private:
		inline static bool ShowLogs = false;
		inline static bool ShowDemoWindow = false;
	private:

		static void DrawDevWindow();		
	public:
		inline static void DrawDev() {
			DrawDevWindow();
			g_logWidget->draw(&ShowLogs);
			if (ShowDemoWindow) {
				ImGui::ShowDemoWindow(&ShowDemoWindow);
			}
		}
	};
	


};