#ifndef DRAWING_H
#define DRAWING_H

#include "pch.h"

class Drawing
{
private:
	inline static LPCSTR lpWindowName = "Skullgirls Palette Editor";
	inline static ImVec2 vWindowSize = { 512, 512 };
	inline static ImGuiWindowFlags WindowFlags = ImGuiWindowFlags_MenuBar;
	inline static bool bDraw = true;
	inline static bool bShow_about_window = false;
	inline static bool bGrouping = true;
	inline static bool bJSONEnable = false;

public:
	static void Active();
	static bool isActive();
	static void Draw();
    static void InitializePreview(ID3D11Device* device,ID3D11DeviceContext* context);
    static void ShutdownPreview();
};

#endif
