// SPDX-License-Identifier: GPL-3.0-or-later
// Schwarmwerk - Copyright (C) 2026 Feine Flammen <https://feineflammen.de>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "interfaces.hpp"
#include <windows.h>
#include <commctrl.h>
#include <cwchar>
#include "theme.hpp"
#include "presets.hpp"
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>

namespace swarm {
namespace {
// Three columns: Instrument (left), the four groups (middle), Hüllkurve & Filter (right).
constexpr int viewW=1150,viewH=668;
constexpr int globalRows[]={Sweep,Budget,Octaves,Field,Output,Glide,BendRange,
    Attack,Decay,Sustain,Release,Cutoff,Resonance,FilterEnv,FilterDecay,VelocityCutoff};
constexpr int groupStart=int(sizeof(globalRows)/sizeof(globalRows[0])), rowCount=groupStart+GroupSize+1, rowPitch=50;
constexpr int shapeStart=7; // first row of the right column
struct Slot {int x,y,w;};
constexpr Slot slot(int row) {
    return row==Sweep?Slot{24,70,1102}:
           row<shapeStart?Slot{24,172+(row-1)*rowPitch,340}:
           row<groupStart?Slot{786,172+(row-shapeStart)*rowPitch,340}:
                          Slot{398,172+(row-groupStart)*rowPitch,352};
}
constexpr RECT matrixRect{24,482,376,570};
constexpr wchar_t iconClaim[]=L"Schwarmwerk.FrameIcon.Owner.1";
constexpr int firstSlider=200, firstMap=300, groupButton=400, newField=410, centerButton=411, assignButton=412, pressureButton=413, pressureSlider=414, bendButton=415, presetButton=416;
constexpr int bendRow=6;
static_assert(globalRows[bendRow]==BendRange && globalRows[shapeStart]==Attack,"row layout");
static_assert(rowCount<50,"control IDs");
constexpr int firstLabel=600, firstValue=650, hintId=701, monitorId=702;
COLORREF rowColor(int row) {
    if(row==Sweep)return theme::panel;
    int index=row<shapeStart?row-1:row<groupStart?row-shapeStart:row-groupStart;
    return (index%2)?theme::rowB:theme::rowA;
}
void fill(HDC dc,RECT box,COLORREF color) {
    SetDCBrushColor(dc,color);
    FillRect(dc,&box,(HBRUSH)GetStockObject(DC_BRUSH));
}
void outline(HDC dc,RECT box,COLORREF color) {
    SetDCBrushColor(dc,color);
    FrameRect(dc,&box,(HBRUSH)GetStockObject(DC_BRUSH));
}
HINSTANCE module() {
    HMODULE m=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&module),&m);
    return m;
}
class Editor final:public IPlugView,public Storage {
    Controller* ctrl;
    HWND hwnd=nullptr;
    HWND slider[rowCount]{},readout[rowCount]{},mapping[rowCount]{},tabs[groups]{},hint=nullptr;
    HFONT normal=nullptr,bold=nullptr,title=nullptr;
    HBITMAP mark=nullptr;
    HWND iconWindow=nullptr;
    HICON smallIcon=nullptr,largeIcon=nullptr,previousSmall=nullptr,previousLarge=nullptr;
    Lights paintedFrame{};
    void syncFrameIcon();
    void restoreFrameIcon();
    void paintMatrix(HDC dc);
    HWND assign=nullptr,bendRoute=nullptr,monitor=nullptr,presetsButton=nullptr;
    void presetMenu();
    void apply(const Values& v);
    void savePreset(const wchar_t* folder);
    void openPresetFile(const wchar_t* folder);
    void loadPreset(const wchar_t* path);
    unsigned shownMidi=~0u;
    double shownSweep=2;
    void sweepReadout();
    void showMidi();
    bool bendSweep() const{return ctrl->values[BendTarget]>=0.5;}
    void place(HWND slider,int pos);
    HWND pressureTitle=nullptr,pressureRoute=nullptr,depthTitle=nullptr,depthSlider=nullptr,depthValue=nullptr;
    int depthId() const{return ctrl->values[PressureTarget]>=0.5?PressureCutoff:PressureWander;}
    bool assigning=false;
    unsigned seen=~0u;
    int group=0,gesture=-1;
public:
    explicit Editor(Controller* c):ctrl(c){c->addRef();}
    ~Editor(){removed();ctrl->release();}
    SWARM_REFS
    tresult PLUGIN_API queryInterface(const TUID iid,void** obj) override {
        if(!obj)return kInvalidArgument;
        SWARM_IFACE(FUnknown_iid,IPlugView)
        SWARM_IFACE(IPlugView_iid,IPlugView)
        *obj=nullptr;return kNoInterface;
    }
    tresult PLUGIN_API isPlatformTypeSupported(FIDString t) override {
        return t && !std::strcmp(t,kPlatformTypeHWND)?kResultOk:kResultFalse;
    }
    tresult PLUGIN_API attached(void* parent,FIDString type) override;
    tresult PLUGIN_API removed() override;
    tresult PLUGIN_API onWheel(float) override{return kResultFalse;}
    tresult PLUGIN_API onKeyDown(char16,int16,int16) override{return kResultFalse;}
    tresult PLUGIN_API onKeyUp(char16,int16,int16) override{return kResultFalse;}
    tresult PLUGIN_API getSize(ViewRect* r) override {if(!r)return kInvalidArgument;*r=ViewRect(0,0,viewW,viewH);return kResultOk;}
    tresult PLUGIN_API onSize(ViewRect* r) override {
        if(!r)return kInvalidArgument;
        if(hwnd)SetWindowPos(hwnd,nullptr,0,0,r->getWidth(),r->getHeight(),SWP_NOMOVE|SWP_NOZORDER);
        return kResultOk;
    }
    tresult PLUGIN_API onFocus(TBool) override{return kResultOk;}
    tresult PLUGIN_API setFrame(IPlugFrame*) override{return kResultOk;}
    tresult PLUGIN_API canResize() override{return kResultFalse;}
    tresult PLUGIN_API checkSizeConstraint(ViewRect*) override{return kResultFalse;}
private:
    int param(int row)const{if(row<groupStart)return globalRows[row];
        int offset=row-groupStart;
        return offset==GroupSize?FirstWidth+group:FirstGroup+group*GroupSize+offset;}
    HWND child(const wchar_t* cls,const wchar_t* txt,DWORD style,int x,int y,int w,int h,int id=0,HFONT font=nullptr,bool visible=true) {
        HWND c=CreateWindowExW(0,cls,txt,WS_CHILD|(visible?WS_VISIBLE:0)|style,x,y,w,h,hwnd,
            reinterpret_cast<HMENU>(INT_PTR(id)),module(),nullptr);
        SendMessageW(c,WM_SETFONT,WPARAM(font?font:normal),TRUE);return c;
    }
    void row(int index,int x,int y,int w,bool hero=false);
    void makeControls();
    void refresh();
    void menu(int row);
    void layoutAssignment();
    struct MenuLine {
        wchar_t label[64]{};
        bool submenu=false;
    };
    void paintMenu(const DRAWITEMSTRUCT& item);
    void drawButton(const DRAWITEMSTRUCT& item);
    LRESULT drawSlider(NMCUSTOMDRAW& item,int row);
    void finishGesture(){if(gesture>=0){ctrl->end(gesture);gesture=-1;}}
    static LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
    LRESULT message(UINT,WPARAM,LPARAM);
};
void Editor::row(int index,int x,int y,int w,bool hero) {
    auto s=spec(param(index));wchar_t name[80];
    MultiByteToWideChar(CP_UTF8,0,s.title,-1,name,80);
    if(index==Sweep)std::wcscpy(name,L"Dur   /   Grundton   /   Moll");
    child(L"STATIC",name,SS_LEFT,x,y,w-157,21,firstLabel+index,bold);
    readout[index]=child(L"STATIC",L"",SS_RIGHT,x+w-93,y,93,21,firstValue+index);
    mapping[index]=child(L"BUTTON",L"CC",BS_OWNERDRAW|WS_TABSTOP,x+w-64,y-3,64,24,firstMap+index,nullptr,false);
    slider[index]=child(TRACKBAR_CLASSW,L"",WS_TABSTOP|TBS_HORZ|TBS_NOTICKS,x-3,y+21,w+6,hero?33:23,firstSlider+index);
    SendMessageW(slider[index],TBM_SETRANGEMAX,FALSE,s.steps?s.steps:12800);
    SendMessageW(slider[index],TBM_SETPAGESIZE,0,s.steps?1:640);
    SendMessageW(slider[index],TBM_SETLINESIZE,0,s.steps?1:16);
    SetWindowTextW(slider[index],name);
}
void Editor::makeControls() {
    auto font=[](int height,int weight){return CreateFontW(-height,0,0,0,weight,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");};
    normal=font(14,FW_NORMAL);bold=font(14,FW_SEMIBOLD);title=font(27,FW_SEMIBOLD);
    mark=LoadBitmapW(module(),MAKEINTRESOURCEW(101));
    child(L"STATIC",L"Schwarmwerk",SS_LEFT,100,14,270,38,0,title);
    presetsButton=child(L"BUTTON",L"Presets",WS_TABSTOP|BS_OWNERDRAW,661,16,118,30,presetButton);
    assign=child(L"BUTTON",L"Zuweisen",WS_TABSTOP|BS_OWNERDRAW,790,16,105,30,assignButton);
    child(L"BUTTON",L"Grundton",WS_TABSTOP|BS_OWNERDRAW,906,16,94,30,centerButton);
    child(L"BUTTON",L"Neues Feld",WS_TABSTOP|BS_OWNERDRAW,1011,16,115,30,newField);
    row(Sweep,24,70,1102,true);
    child(L"STATIC",L"Instrument",SS_LEFT,24,132,290,24,0,bold);
    child(L"STATIC",L"Hüllkurve & Filter",SS_LEFT|SS_NOPREFIX,786,132,290,24,0,bold);
    for(int i=1;i<groupStart;++i){auto s=slot(i);row(i,s.x,s.y,s.w);}
    {
        int y=slot(bendRow).y;
        HWND label=GetDlgItem(hwnd,firstLabel+bendRow);
        SetWindowTextW(label,L"Pitchbend");
        SetWindowPos(label,nullptr,0,0,82,21,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        bendRoute=child(L"BUTTON",L"",WS_TABSTOP|BS_OWNERDRAW,110,y-3,88,24,bendButton);
    }
    for(int i=0;i<groups;++i) {
        wchar_t label[18];std::swprintf(label,18,L"Gruppe %d",i+1);
        tabs[i]=child(L"BUTTON",label,WS_TABSTOP|BS_OWNERDRAW,
            398+i*89,127,85,29,groupButton+i);
    }
    for(int i=0;i<=GroupSize;++i){auto s=slot(groupStart+i);row(groupStart+i,s.x,s.y,s.w);}
    hint=child(L"STATIC",L"",SS_LEFT,24,637,1102,27,hintId,nullptr,false);
    monitor=child(L"STATIC",L"MIDI: noch nichts empfangen",SS_LEFT|SS_NOPREFIX,24,578,352,20,monitorId);
    pressureTitle=child(L"STATIC",L"Aftertouch",SS_LEFT,24,638,84,22,0,bold,false);
    pressureRoute=child(L"BUTTON",L"",WS_TABSTOP|BS_OWNERDRAW,112,632,134,29,pressureButton,nullptr,false);
    depthTitle=child(L"STATIC",L"Stärke",SS_LEFT,272,638,55,22,0,bold,false);
    depthSlider=child(TRACKBAR_CLASSW,L"Aftertouch-Stärke",WS_TABSTOP|TBS_HORZ|TBS_NOTICKS,
        332,632,310,29,pressureSlider,nullptr,false);
    SendMessageW(depthSlider,TBM_SETRANGEMAX,FALSE,1000);
    SendMessageW(depthSlider,TBM_SETPAGESIZE,0,100);
    depthValue=child(L"STATIC",L"",SS_RIGHT,651,638,99,22,0,nullptr,false);
    layoutAssignment();
    refresh();
}
void Editor::layoutAssignment() {
    for(int row=0;row<rowCount;++row) {
        auto s=slot(row);
        int right=s.x+s.w,y=s.y;
        SetWindowPos(readout[row],nullptr,right-93-(assigning?70:0),y,93,21,
                     SWP_NOACTIVATE|SWP_NOZORDER);
        ShowWindow(mapping[row],assigning?SW_SHOWNA:SW_HIDE);
    }

    InvalidateRect(hwnd,nullptr,TRUE);
    InvalidateRect(assign,nullptr,TRUE);
}
void Editor::refresh() {
    seen=ctrl->revision;
    for(HWND tab:tabs)InvalidateRect(tab,nullptr,FALSE);
    for(int r=0;r<rowCount;++r) {
        int id=param(r),steps=spec(id).steps;
        char b[80];wchar_t value[80],ccText[18];
        // The sweep readout shows what sounds, including glide and the bend wheel.
        double shown=r==Sweep && ctrl->haveSweep?normalized(Sweep,ctrl->sweepNow*100):ctrl->values[id];
        display(id,shown,b,sizeof(b));
        MultiByteToWideChar(CP_UTF8,0,b,-1,value,80);
        if(assigning) {
            int cc=ctrl->assigned(id);
            if(ctrl->learning==id)std::wcscpy(ccText,L"Lernt …");
            else if(cc>=0)std::swprintf(ccText,18,L"CC %d",cc);
            else std::wcscpy(ccText,L"CC …");
            SetWindowTextW(mapping[r],ccText);
        }
        if(r==bendRow && bendSweep())std::wcscpy(value,L"Dur ↔ Moll");
        SetWindowTextW(readout[r],value);
        place(slider[r],int(std::round(ctrl->values[id]*(steps?steps:12800))));
    }
    SetWindowTextW(bendRoute,bendSweep()?L"Sweep":L"Tonhöhe");
    InvalidateRect(bendRoute,nullptr,FALSE);
    EnableWindow(slider[bendRow],!bendSweep());
    bool waiting=assigning && ctrl->learning>=0;
    ShowWindow(hint,waiting?SW_SHOWNA:SW_HIDE);
    for(HWND h:{pressureTitle,pressureRoute,depthTitle,depthSlider,depthValue})
        ShowWindow(h,assigning && !waiting?SW_SHOWNA:SW_HIDE);
    if(waiting)SetWindowTextW(hint,
        ctrl->learnNotice==1?L"Das Pitchbend-Rad lässt sich nur auf „Dur / Grundton / Moll“ oder „Pitchbend“ lernen.":
        ctrl->learnNotice==2?L"Aftertouch hat eigene Ziele: Lernen abbrechen und unten unter „Aftertouch“ einstellen.":
        L"MIDI-Learn ist aktiv. Jetzt einen Hardware-Regler bewegen oder im CC-Menü abbrechen.");
    if(assigning && !waiting){
        int id=depthId();
        SetWindowTextW(pressureRoute,id==PressureCutoff?L"Ziel: Cutoff":L"Ziel: Wanderung");
        wchar_t amount[32];std::swprintf(amount,32,L"%.1f %ls",plain(id,ctrl->values[id]),id==PressureCutoff?L"Okt.":L"ct");
        SetWindowTextW(depthValue,amount);
        place(depthSlider,int(std::round(ctrl->values[id]*1000)));
    }
}
void Editor::menu(int rowIndex) {
    if(!assigning)return;
    int id=param(rowIndex);
    HMENU m=CreatePopupMenu();if(!m)return;
    std::array<MenuLine,3+8+128> lines{};
    size_t used=0;
    auto append=[&](HMENU parent,const wchar_t* label,UINT command,HMENU submenu=nullptr,bool checked=false){
        auto& entry=lines[used++];
        std::swprintf(entry.label,64,L"%ls",label);entry.submenu=submenu!=nullptr;
        MENUITEMINFOW info{};info.cbSize=sizeof(info);
        info.fMask=MIIM_FTYPE|MIIM_STRING|MIIM_ID|MIIM_DATA|MIIM_STATE;
        info.fType=MFT_OWNERDRAW;info.dwTypeData=entry.label;info.wID=command;
        info.dwItemData=reinterpret_cast<ULONG_PTR>(&entry);
        info.fState=checked?MFS_CHECKED:MFS_ENABLED;
        if(submenu){info.fMask|=MIIM_SUBMENU;info.hSubMenu=submenu;}
        InsertMenuItemW(parent,UINT(-1),TRUE,&info);
    };
    append(m,ctrl->learning==id?L"Lernen abbrechen":L"MIDI lernen",1);
    append(m,L"Zuweisung entfernen",2);
    int assigned=ctrl->assigned(id);
    append(m,L"CC 1  ·  Modulationsrad",101,nullptr,assigned==1);
    for(int start=0;start<128;start+=16) {
        HMENU sub=CreatePopupMenu();wchar_t b[40];
        if(!sub)continue;
        for(int c=start;c<start+16;++c) {
            std::swprintf(b,40,L"CC %d",c);
            append(sub,b,100+c,nullptr,assigned==c);
        }
        std::swprintf(b,40,L"CC %d – %d",start,start+15);
        append(m,b,0,sub);
    }
    HBRUSH menuBrush=CreateSolidBrush(theme::panel);
    MENUINFO background{};background.cbSize=sizeof(background);
    background.fMask=MIM_BACKGROUND|MIM_APPLYTOSUBMENUS;background.hbrBack=menuBrush;
    SetMenuInfo(m,&background);
    RECT r;GetWindowRect(mapping[rowIndex],&r);
    int choice=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTALIGN,r.right,r.bottom,0,hwnd,nullptr);
    DestroyMenu(m);DeleteObject(menuBrush);
    if(choice==1){ctrl->learning=ctrl->learning==id?-1:id;ctrl->learnNotice=0;++ctrl->revision;}
    if(choice==2)ctrl->assign(id,-1);
    if(choice>=100)ctrl->assign(id,choice-100);
    refresh();
}
// Own presets live in Documents\Schwarmwerk\Presets.
static bool presetFolder(wchar_t* out) {
    wchar_t documents[MAX_PATH];
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_PERSONAL|CSIDL_FLAG_CREATE,nullptr,SHGFP_TYPE_CURRENT,documents)))return false;
    std::swprintf(out,MAX_PATH,L"%ls\\Schwarmwerk",documents);CreateDirectoryW(out,nullptr);
    std::swprintf(out,MAX_PATH,L"%ls\\Schwarmwerk\\Presets",documents);CreateDirectoryW(out,nullptr);
    return GetFileAttributesW(out)!=INVALID_FILE_ATTRIBUTES;
}
void Editor::apply(const Values& v) {
    finishGesture();
    for(int id=0;id<count;++id)
        if(v[id]!=ctrl->values[id]){ctrl->begin(id);ctrl->edit(id,v[id]);ctrl->end(id);}
    refresh();
}
void Editor::presetMenu() {
    finishGesture();
    HMENU m=CreatePopupMenu();if(!m)return;
    constexpr int maxFiles=48;
    std::array<MenuLine,presetCount+maxFiles+8> lines{};
    size_t used=0;
    auto append=[&](HMENU parent,const wchar_t* label,UINT command,HMENU submenu=nullptr){
        if(used>=lines.size())return;
        auto& entry=lines[used++];
        std::swprintf(entry.label,64,L"%ls",label);entry.submenu=submenu!=nullptr;
        MENUITEMINFOW info{};info.cbSize=sizeof(info);
        info.fMask=MIIM_FTYPE|MIIM_STRING|MIIM_ID|MIIM_DATA|MIIM_STATE;
        info.fType=MFT_OWNERDRAW;info.dwTypeData=entry.label;info.wID=command;
        info.dwItemData=reinterpret_cast<ULONG_PTR>(&entry);info.fState=MFS_ENABLED;
        if(submenu){info.fMask|=MIIM_SUBMENU;info.hSubMenu=submenu;}
        InsertMenuItemW(parent,UINT(-1),TRUE,&info);
    };
    for(int i=0;i<presetCount;++i) {
        wchar_t name[64];MultiByteToWideChar(CP_UTF8,0,presets[i].name,-1,name,64);
        append(m,name,UINT(1+i));
    }
    wchar_t folder[MAX_PATH]{};
    bool haveFolder=presetFolder(folder);
    static std::array<std::array<wchar_t,MAX_PATH>,maxFiles> files{};
    int fileCount=0;
    if(HMENU own=haveFolder?CreatePopupMenu():nullptr) {
        wchar_t pattern[MAX_PATH];std::swprintf(pattern,MAX_PATH,L"%ls\\*.swpreset",folder);
        WIN32_FIND_DATAW found{};
        HANDLE search=FindFirstFileW(pattern,&found);
        if(search!=INVALID_HANDLE_VALUE) {
            do {
                if(fileCount>=maxFiles || (found.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))continue;
                std::swprintf(files[fileCount].data(),MAX_PATH,L"%ls\\%ls",folder,found.cFileName);
                wchar_t name[64];std::swprintf(name,64,L"%ls",found.cFileName);
                if(wchar_t* dot=std::wcsrchr(name,L'.'))*dot=0;
                append(own,name,UINT(100+fileCount));++fileCount;
            } while(FindNextFileW(search,&found));
            FindClose(search);
        }
        if(!fileCount)append(own,L"(noch keine gespeichert)",0);
        append(own,L"Ordner öffnen",90);
        append(m,L"Eigene Presets",0,own);
    }
    append(m,L"Klang speichern …",91);
    append(m,L"Preset-Datei laden …",92);
    HBRUSH menuBrush=CreateSolidBrush(theme::panel);
    MENUINFO background{};background.cbSize=sizeof(background);
    background.fMask=MIM_BACKGROUND|MIM_APPLYTOSUBMENUS;background.hbrBack=menuBrush;
    SetMenuInfo(m,&background);
    RECT r;GetWindowRect(presetsButton,&r);
    int choice=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN,r.left,r.bottom,0,hwnd,nullptr);
    DestroyMenu(m);DeleteObject(menuBrush);
    if(choice>=1 && choice<=presetCount)apply(presetValues(choice-1,ctrl->values));
    else if(choice>=100 && choice<100+fileCount)loadPreset(files[choice-100].data());
    else if(choice==90 && haveFolder)ShellExecuteW(nullptr,L"open",folder,nullptr,nullptr,SW_SHOWNORMAL);
    else if(choice==91)savePreset(haveFolder?folder:nullptr);
    else if(choice==92)openPresetFile(haveFolder?folder:nullptr);
}
void Editor::savePreset(const wchar_t* folder) {
    wchar_t path[MAX_PATH]=L"Mein Klang.swpreset";
    OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=GetAncestor(hwnd,GA_ROOT);
    o.lpstrFilter=L"Schwarmwerk-Preset (*.swpreset)\0*.swpreset\0";
    o.lpstrFile=path;o.nMaxFile=MAX_PATH;o.lpstrInitialDir=folder;o.lpstrDefExt=L"swpreset";
    o.lpstrTitle=L"Klang als Preset speichern";
    o.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(!GetSaveFileNameW(&o))return;
    std::FILE* f=_wfopen(path,L"wb");
    bool ok=writePreset(f,ctrl->values);
    if(f)ok=std::fclose(f)==0 && ok;
    if(!ok)MessageBoxW(o.hwndOwner,L"Das Preset konnte nicht gespeichert werden.",L"Schwarmwerk",MB_OK|MB_ICONWARNING);
}
void Editor::openPresetFile(const wchar_t* folder) {
    wchar_t path[MAX_PATH]{};
    OPENFILENAMEW o{};o.lStructSize=sizeof(o);o.hwndOwner=GetAncestor(hwnd,GA_ROOT);
    o.lpstrFilter=L"Schwarmwerk-Preset (*.swpreset)\0*.swpreset\0Alle Dateien\0*.*\0";
    o.lpstrFile=path;o.nMaxFile=MAX_PATH;o.lpstrInitialDir=folder;
    o.lpstrTitle=L"Preset laden";
    o.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(GetOpenFileNameW(&o))loadPreset(path);
}
void Editor::loadPreset(const wchar_t* path) {
    std::FILE* f=_wfopen(path,L"rb");
    Values v{};
    bool ok=readPreset(f,ctrl->values,v);
    if(f)std::fclose(f);
    if(ok)apply(v);
    else MessageBoxW(GetAncestor(hwnd,GA_ROOT),L"Diese Datei ist kein Schwarmwerk-Preset.",L"Schwarmwerk",MB_OK|MB_ICONWARNING);
}
void Editor::paintMenu(const DRAWITEMSTRUCT& item) {
    auto* line=reinterpret_cast<const MenuLine*>(item.itemData);
    if(!line)return;
    HDC dc=item.hDC;
    bool selected=item.itemState&ODS_SELECTED;
    COLORREF ink=selected?theme::track:theme::text;
    fill(dc,item.rcItem,selected?theme::accent:theme::panel);
    int saved=SaveDC(dc);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);SelectObject(dc,normal);
    RECT textBox=item.rcItem;textBox.left+=23;
    DrawTextW(dc,line->label,-1,&textBox,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    if(item.itemState&ODS_CHECKED) {
        int mid=(item.rcItem.top+item.rcItem.bottom)/2;
        fill(dc,{item.rcItem.left+8,mid-3,item.rcItem.left+14,mid+3},selected?theme::track:theme::accent);
    }
    if(line->submenu) {
        textBox.right-=8;
        DrawTextW(dc,L"›",-1,&textBox,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
    }
    RestoreDC(dc,saved);
}
void Editor::drawButton(const DRAWITEMSTRUCT& item) {
    HDC dc=item.hDC;
    int id=int(item.CtlID);
    bool tab=id>=groupButton && id<groupButton+groups;
    bool map=id>=firstMap && id<firstMap+rowCount;
    bool active=(tab && id==groupButton+group) || (id==assignButton && assigning) || (id==bendButton && bendSweep());
    bool armed=map && ctrl->learning==param(id-firstMap);
    bool pressed=item.itemState&ODS_SELECTED;
    COLORREF surface=active?theme::accent:armed?theme::learning:pressed?theme::panel:theme::button;
    RECT box=item.rcItem;
    fill(dc,box,surface);outline(dc,box,active?theme::accent:theme::line);
    if(tab)fill(dc,{box.left+1,box.bottom-3,box.right-1,box.bottom-1},theme::groupColors[id-groupButton]);
    wchar_t caption[64]{};
    GetWindowTextW(item.hwndItem,caption,64);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,(item.itemState&ODS_DISABLED)?theme::disabled:(active||armed)?theme::track:theme::text);
    auto prev=SelectObject(dc,active?bold:normal);
    DrawTextW(dc,caption,-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(dc,prev);
    if((item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT)) {
        InflateRect(&box,-3,-3);outline(dc,box,active?theme::track:theme::accent);
    }
}
// The trackbar only invalidates its old and new thumb. The custom track is drawn
// across the whole control, so repaint all of it, or stale pieces remain.
void Editor::place(HWND h,int pos) {
    if(SendMessageW(h,TBM_GETPOS,0,0)==pos)return;
    SendMessageW(h,TBM_SETPOS,TRUE,pos);
    InvalidateRect(h,nullptr,FALSE);
}
void Editor::sweepReadout() {
    shownSweep=ctrl->sweepNow;
    char b[80];wchar_t value[80];
    display(Sweep,normalized(Sweep,shownSweep*100),b,sizeof(b));
    MultiByteToWideChar(CP_UTF8,0,b,-1,value,80);
    SetWindowTextW(readout[Sweep],value);
    InvalidateRect(slider[Sweep],nullptr,FALSE);
}
void Editor::showMidi() {
    shownMidi=ctrl->midiRevision;
    auto m=ctrl->midi;
    constexpr const wchar_t* names[]={L"C",L"C#",L"D",L"D#",L"E",L"F",L"F#",L"G",L"G#",L"A",L"A#",L"H"};
    wchar_t t[96];int ch=m.channel+1;
    switch(m.kind) {
    case 1:std::swprintf(t,96,L"MIDI: Note %ls%d · Kanal %d",names[m.number%12],m.number/12-1,ch);break;
    case 2:std::swprintf(t,96,L"MIDI: Pitchbend %+.2f · Kanal %d",m.value,ch);break;
    case 3:std::swprintf(t,96,L"MIDI: Sustain %ls · Kanal %d",m.value>0?L"an":L"aus",ch);break;
    case 4:std::swprintf(t,96,L"MIDI: Aftertouch %.0f %% · Kanal %d",m.value*100,ch);break;
    case 5:std::swprintf(t,96,L"MIDI: Poly-Aftertouch %ls%d %.0f %% · Kanal %d",names[m.number%12],m.number/12-1,m.value*100,ch);break;
    case 6:std::swprintf(t,96,L"Host meldet CC %d · Kanal %d",m.number,ch);break;
    case 9:std::swprintf(t,96,L"MIDI: CC %d = %d",m.number,int(std::lround(m.value*127)));break;
    case 10:std::swprintf(t,96,L"MIDI: Note %ls%d doppelt erhalten · Kanal %d",names[m.number%12],m.number/12-1,ch);break;
    case 7:std::swprintf(t,96,L"Host meldet Pitchbend · Kanal %d",ch);break;
    case 8:std::swprintf(t,96,L"Host meldet Aftertouch · Kanal %d",ch);break;
    default:return;
    }
    SetWindowTextW(monitor,t);
}
LRESULT Editor::drawSlider(NMCUSTOMDRAW& item,int row) {
    if(item.dwDrawStage!=CDDS_PREPAINT)return CDRF_DODEFAULT;
    HWND h=item.hdr.hwndFrom;
    RECT area{},thumb{},channel{};
    GetClientRect(h,&area);
    // Paint into an off-screen bitmap first, so a full repaint does not flicker.
    HDC memory=CreateCompatibleDC(item.hdc);
    HBITMAP canvas=memory?CreateCompatibleBitmap(item.hdc,area.right,area.bottom):nullptr;
    HGDIOBJ previous=canvas?SelectObject(memory,canvas):nullptr;
    HDC dc=canvas?memory:item.hdc;
    COLORREF ink=IsWindowEnabled(h)?theme::accent:theme::disabled;
    SendMessageW(h,TBM_GETTHUMBRECT,0,LPARAM(&thumb));
    SendMessageW(h,TBM_GETCHANNELRECT,0,LPARAM(&channel));
    fill(dc,area,row<0?theme::background:rowColor(row));
    int half=(thumb.right-thumb.left)/2;
    // Place the thumb from the value itself. The control's own thumb rectangle can lag behind.
    LRESULT lo=SendMessageW(h,TBM_GETRANGEMIN,0,0),hi=SendMessageW(h,TBM_GETRANGEMAX,0,0),pos=SendMessageW(h,TBM_GETPOS,0,0);
    int mid=(area.top+area.bottom)/2;
    int start=channel.left+half, end=channel.right-half;
    int x=start+(hi>lo?int(std::lround(double(pos-lo)*(end-start)/double(hi-lo))):0);
    fill(dc,{start,mid-3,end+1,mid+3},theme::track);
    int origin=start,sound=x;
    if(row==Sweep) {
        origin=start+int(std::round(center*(end-start)));
        fill(dc,{origin,mid-8,origin+1,mid+8},theme::muted);
        // The bar shows the sweep that sounds; the solid thumb stays the slider value.
        if(ctrl->haveSweep)sound=start+int(std::lround(normalized(Sweep,ctrl->sweepNow*100)*(end-start)));
    }
    fill(dc,{std::min(sound,origin),mid-2,std::max(sound,origin)+1,mid+2},ink);
    if(std::abs(sound-x)>2)outline(dc,{sound-3,mid-8,sound+4,mid+8},ink);
    fill(dc,{x-3,mid-8,x+4,mid+8},ink);
    if(GetFocus()==h)outline(dc,area,theme::muted);
    if(canvas) {
        BitBlt(item.hdc,0,0,area.right,area.bottom,memory,0,0,SRCCOPY);
        SelectObject(memory,previous);DeleteObject(canvas);
    }
    if(memory)DeleteDC(memory);
    return CDRF_SKIPDEFAULT;
}
void Editor::paintMatrix(HDC dc) {
    // A single DIB blit for 1024 LEDs. Four consecutive rows belong to each group.
    constexpr int cell=5,w=64*cell,h=16*cell;
    std::array<uint32_t,w*h> pixels;
    auto packed=[](COLORREF c){return (uint32_t(GetRValue(c))<<16)|(uint32_t(GetGValue(c))<<8)|GetBValue(c);};
    uint32_t off=packed(theme::track);
    pixels.fill(packed(theme::background));
    for(int i=0;i<1024;++i) {
        constexpr COLORREF color=theme::accent;
        int b=paintedFrame[i];
        auto mix=[&](unsigned dark,unsigned lit){return (dark*(255-b)+lit*b+127)/255;};
        uint32_t dot=b?((mix(GetRValue(theme::track),GetRValue(color))<<16)|
                        (mix(GetGValue(theme::track),GetGValue(color))<<8)|
                         mix(GetBValue(theme::track),GetBValue(color))):off;
        int origin=(i/64)*cell*w+(i%64)*cell;
        for(int y=0;y<cell-1;++y)std::fill_n(pixels.data()+origin+y*w,cell-1,dot);
    }
    BITMAPINFO info{};auto& header=info.bmiHeader;
    header.biSize=sizeof(header);header.biWidth=w;header.biHeight=-h;
    header.biPlanes=1;header.biBitCount=32;header.biCompression=BI_RGB;
    StretchDIBits(dc,matrixRect.left,matrixRect.top,matrixRect.right-matrixRect.left,
        matrixRect.bottom-matrixRect.top,0,0,w,h,pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
}
void Editor::restoreFrameIcon() {
    if(iconWindow && IsWindow(iconWindow) && GetPropW(iconWindow,iconClaim)==this) {
        if((HICON)SendMessageW(iconWindow,WM_GETICON,ICON_SMALL,0)==smallIcon)
            SendMessageW(iconWindow,WM_SETICON,ICON_SMALL,(LPARAM)previousSmall);
        if((HICON)SendMessageW(iconWindow,WM_GETICON,ICON_BIG,0)==largeIcon)
            SendMessageW(iconWindow,WM_SETICON,ICON_BIG,(LPARAM)previousLarge);
        RemovePropW(iconWindow,iconClaim);
    }
    iconWindow=nullptr;
}
void Editor::syncFrameIcon() {
    HWND top=GetAncestor(hwnd,GA_ROOT);
    if(iconWindow && top!=iconWindow)restoreFrameIcon();
    if(!top || top==hwnd || top==iconWindow || !smallIcon || !largeIcon)return;
    if((GetWindowLongPtrW(top,GWL_STYLE)&WS_CAPTION)!=WS_CAPTION || GetPropW(top,iconClaim))return;
    DWORD pid=0;GetWindowThreadProcessId(top,&pid);
    if(pid!=GetCurrentProcessId())return;
    // A docked UI belongs to the DAW. A floating editor has its own tightly
    // fitted client area and either a named editor caption or an owning window.
    RECT client{},editor{};GetClientRect(top,&client);GetClientRect(hwnd,&editor);
    if(client.right<editor.right-4 || client.bottom<editor.bottom-4 ||
       client.right>editor.right+100 || client.bottom>editor.bottom+160)return;
    if(!GetWindow(top,GW_OWNER)) {
        // Some hosts create an unowned shell with a generic caption. Accept
        // an exact-fitting shell only when the editor is its sole visible path.
        bool exclusive=std::abs(client.right-editor.right)<=4 && std::abs(client.bottom-editor.bottom)<=4;
        for(HWND child=hwnd;exclusive && child && child!=top;child=GetParent(child)) {
            for(HWND sib=GetWindow(child,GW_HWNDFIRST);sib;sib=GetWindow(sib,GW_HWNDNEXT))
                if(sib!=child && IsWindowVisible(sib)){exclusive=false;break;}
        }
        wchar_t caption[256]{};GetWindowTextW(top,caption,256);
        CharLowerBuffW(caption,DWORD(std::wcslen(caption)));
        if((!exclusive && !std::wcsstr(caption,L"schwarmwerk")) || GetMenu(top))return;
    }
    if(!SetPropW(top,iconClaim,this))return;
    iconWindow=top;
    previousSmall=(HICON)SendMessageW(top,WM_SETICON,ICON_SMALL,(LPARAM)smallIcon);
    previousLarge=(HICON)SendMessageW(top,WM_SETICON,ICON_BIG,(LPARAM)largeIcon);
}
LRESULT Editor::message(UINT msg,WPARAM w,LPARAM l) {
    if(msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLORBTN) {
        HDC dc=(HDC)w;
        int id=GetDlgCtrlID((HWND)l);
        COLORREF surface=theme::background,foreground=theme::text;
        if(id>=firstLabel && id<firstLabel+rowCount)surface=rowColor(id-firstLabel);
        if(id>=firstValue && id<firstValue+rowCount) {
            surface=rowColor(id-firstValue);foreground=theme::accent;
        }
        if(id>=firstSlider && id<firstSlider+rowCount)surface=rowColor(id-firstSlider);
        if(id==hintId || id==monitorId)foreground=theme::muted;
        SetTextColor(dc,foreground);SetBkColor(dc,surface);SetDCBrushColor(dc,surface);
        return LRESULT(GetStockObject(DC_BRUSH));
    }
    if(msg==WM_MEASUREITEM && l) {
        auto& item=*reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if(item.CtlType==ODT_MENU){item.itemWidth=230;item.itemHeight=24;return TRUE;}
    }
    if(msg==WM_DRAWITEM && l) {
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if(item.CtlType==ODT_MENU){paintMenu(item);return TRUE;}
        if(item.CtlType==ODT_BUTTON){drawButton(item);return TRUE;}
    }
    if(msg==WM_NOTIFY && l) {
        auto* hdr=reinterpret_cast<NMHDR*>(l);
        if(hdr->code==NM_CUSTOMDRAW && hdr->idFrom==pressureSlider)
            return drawSlider(*reinterpret_cast<NMCUSTOMDRAW*>(l),-1);
        int row=int(hdr->idFrom)-firstSlider;
        if(hdr->code==NM_CUSTOMDRAW && row>=0 && row<rowCount)
            return drawSlider(*reinterpret_cast<NMCUSTOMDRAW*>(l),row);
    }
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT) {
        PAINTSTRUCT ps;HDC dc=BeginPaint(hwnd,&ps);
        fill(dc,ps.rcPaint,theme::background);
        if(mark) {
            HDC src=CreateCompatibleDC(dc);
            auto old=SelectObject(src,mark);
            BitBlt(dc,22,7,70,45,src,0,0,SRCCOPY);
            SelectObject(src,old);DeleteDC(src);
        }
        fill(dc,{12,58,1138,124},theme::panel);
        fill(dc,{12,58,1138,59},theme::line);
        for(int row=1;row<rowCount;++row) {
            auto s=slot(row);
            fill(dc,{s.x-12,s.y-7,s.x+s.w+12,s.y+42},rowColor(row));
        }
        RECT intersect{};
        if(IntersectRect(&intersect,&matrixRect,&ps.rcPaint))paintMatrix(dc);
        EndPaint(hwnd,&ps);return 0;
    }
    if(msg==WM_TIMER){
        int route=ctrl->pendingBendTarget.exchange(-1);
        if(route>=0){finishGesture();ctrl->begin(BendTarget);ctrl->edit(BendTarget,route);ctrl->end(BendTarget);}
        if(seen!=ctrl->revision)refresh();
        if(IsWindowVisible(hwnd)) {
            if(!iconWindow || GetAncestor(hwnd,GA_ROOT)!=iconWindow)syncFrameIcon();
            ctrl->pollLights();
            if(paintedFrame!=ctrl->frame){paintedFrame=ctrl->frame;InvalidateRect(hwnd,&matrixRect,FALSE);}
            if(shownMidi!=ctrl->midiRevision)showMidi();
            if(ctrl->haveSweep && std::abs(ctrl->sweepNow-shownSweep)>0.0005)sweepReadout();
        }
        return 0;
    }
    if(msg==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
        int cmd=LOWORD(w);
        if(cmd==pressureButton && assigning) {
            finishGesture();ctrl->begin(PressureTarget);
            ctrl->edit(PressureTarget,depthId()==PressureWander?1:0);
            ctrl->end(PressureTarget);refresh();return 0;
        }
        if(cmd==presetButton){presetMenu();return 0;}
        if(cmd==bendButton) {
            finishGesture();ctrl->begin(BendTarget);
            ctrl->edit(BendTarget,bendSweep()?0:1);
            ctrl->end(BendTarget);refresh();return 0;
        }
        if(cmd==assignButton) {
            finishGesture();
            assigning=!assigning;
            if(!assigning){ctrl->learning=-1;++ctrl->revision;}
            layoutAssignment();refresh();return 0;
        }
        if(cmd>=firstMap && cmd<firstMap+rowCount){menu(cmd-firstMap);return 0;}
        if(cmd>=groupButton && cmd<groupButton+groups){finishGesture();
            int next=cmd-groupButton;
            if(next!=group && ownerGroup(ctrl->learning)>=0){ctrl->learning=-1;++ctrl->revision;}
            group=next;refresh();return 0;}
        if(cmd==newField || cmd==centerButton) {
            int id=cmd==newField?Field:Sweep;
            double v=id==Field?normalized(id,1+int(plain(Field,ctrl->values[Field]))%128):center;
            ctrl->begin(id);ctrl->edit(id,v);ctrl->end(id);refresh();return 0;
        }
    }
    if(msg==WM_HSCROLL && l) {
        int row=GetDlgCtrlID((HWND)l)-firstSlider;
        bool pressure=(HWND)l==depthSlider && assigning;
        if(!pressure && (row<0 || row>=rowCount))return 0;
        int id=pressure?depthId():param(row);
        if(LOWORD(w)==TB_ENDTRACK){finishGesture();return 0;}
        bool drag=LOWORD(w)==TB_THUMBTRACK || LOWORD(w)==TB_THUMBPOSITION;
        if(gesture!=id){finishGesture();ctrl->begin(id);gesture=id;}
        double x=double(SendMessageW((HWND)l,TBM_GETPOS,0,0))/SendMessageW((HWND)l,TBM_GETRANGEMAX,0,0);
        ctrl->edit(id,x);if(!drag)finishGesture();
        InvalidateRect((HWND)l,nullptr,FALSE);refresh();return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
LRESULT CALLBACK Editor::procedure(HWND h,UINT m,WPARAM w,LPARAM l) {
    auto* self=reinterpret_cast<Editor*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_NCCREATE){self=static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->hwnd=h;SetWindowLongPtrW(h,GWLP_USERDATA,LONG_PTR(self));}
    if(m==WM_NCDESTROY){SetWindowLongPtrW(h,GWLP_USERDATA,0);if(self)self->hwnd=nullptr;}
    return self && m!=WM_NCDESTROY?self->message(m,w,l):DefWindowProcW(h,m,w,l);
}
tresult Editor::attached(void* parent,FIDString type) {
    if(hwnd || !parent || isPlatformTypeSupported(type)!=kResultOk)return kResultFalse;
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES};InitCommonControlsEx(&common);
    WNDCLASSW wc{};wc.lpfnWndProc=procedure;wc.hInstance=module();wc.lpszClassName=L"Schwarmwerk.Editor.1";
    wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return kResultFalse;
    HWND h=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"Schwarmwerk",
        WS_VISIBLE|WS_CHILD|WS_CLIPCHILDREN,0,0,viewW,viewH,(HWND)parent,nullptr,wc.hInstance,this);
    if(!h)return kResultFalse;
    auto icon=[&](int x,int y){return (HICON)LoadImageW(module(),MAKEINTRESOURCEW(102),IMAGE_ICON,
        GetSystemMetrics(x),GetSystemMetrics(y),LR_SHARED);};
    smallIcon=icon(SM_CXSMICON,SM_CYSMICON);largeIcon=icon(SM_CXICON,SM_CYICON);
    makeControls();syncFrameIcon();SetTimer(h,1,40,nullptr);InvalidateRect(h,nullptr,TRUE);return kResultOk;
}
tresult Editor::removed() {
    finishGesture();ctrl->learning=-1;
    restoreFrameIcon();paintedFrame.fill(0);
    if(hwnd){KillTimer(hwnd,1);DestroyWindow(hwnd);}
    for(HFONT* f:{&normal,&bold,&title})if(*f){DeleteObject(*f);*f=nullptr;}
    if(mark){DeleteObject(mark);mark=nullptr;}
    assigning=false;
    return kResultOk;
}
}
void releaseWindowClass(){UnregisterClassW(L"Schwarmwerk.Editor.1",module());}
IPlugView* makeView(Controller* c){return new Editor(c);}
}
