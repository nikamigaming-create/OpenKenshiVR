// SPDX-License-Identifier: GPL-3.0-or-later
// Each native window keeps its own draw scope and native widget hit testing.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <map>
#include <set>
#include <string>
#include <algorithm>
#include <cstdio>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_LayerManager.h>
#include <mygui/MyGUI_LayerNode.h>
#include <mygui/MyGUI_RenderManager.h>
#include <mygui/MyGUI_IRenderTarget.h>
#include <mygui/MyGUI_EditBox.h>
#include <ogre/OgreVector3.h>
#include <kenshi/Dialogue.h>
#include <core/Functions.h>
#include "ui_surfaces.hpp"
namespace okvr_game {
namespace {
struct Record {
    MyGUI::Widget* widget;MyGUI::ILayerNode* node;std::string originalLayer,name;
    OkvrUiSurfaceInfo info;bool visible,moved,wristAdornment;
    Record():widget(0),node(0),visible(false),moved(false),wristAdornment(false){memset(&info,0,sizeof(info));}
};
std::map<MyGUI::Widget*,Record> records;
std::map<MyGUI::ILayerNode*,uint64_t> nodes;
uint64_t nextId=1;
SRWLOCK snapshotLock=SRWLOCK_INIT;
SRWLOCK nodeLock=SRWLOCK_INIT;
OkvrUiSurfaceInfo snapshot[OKVR_MAX_UI_SURFACES];unsigned snapshotCount=0;
void (*scope)(uint64_t)=0;void (*note)(const char*)=0;
void (*renderOriginal)(MyGUI::LayerNode*,MyGUI::IRenderTarget*,bool)=0;
MyGUI::Widget* (*pickOriginal)(MyGUI::LayerManager*,int,int)=0;
void (*unlinkOriginal)(MyGUI::LayerManager*,MyGUI::Widget*)=0;
__declspec(thread) uint64_t drawing=0;
__declspec(thread) MyGUI::Widget* selected=0;
std::map<MyGUI::Widget*,Ogre::Vector3> speech;
volatile LONG viewWidth=0,viewHeight=0;
bool suspended=false;
bool reattaching=false;
struct ReattachGuard {
    bool previous;
    ReattachGuard():previous(reattaching){reattaching=true;}
    ~ReattachGuard(){reattaching=previous;}
};

void render(MyGUI::LayerNode* self,MyGUI::IRenderTarget* target,bool update) {
    const uint64_t previous=drawing;
    AcquireSRWLockShared(&nodeLock);
    std::map<MyGUI::ILayerNode*,uint64_t>::const_iterator found=nodes.find(self);
    if(found!=nodes.end())drawing=found->second;
    ReleaseSRWLockShared(&nodeLock);
    if(scope)scope(drawing);
    try {renderOriginal(self,target,update);}catch(...){drawing=previous;if(scope)scope(previous);throw;}
    drawing=previous;if(scope)scope(previous);
}
MyGUI::Widget* pick(MyGUI::LayerManager* self,int x,int y) {
    if(!selected)return pickOriginal(self,x,y);
    const std::map<MyGUI::Widget*,Record>::const_iterator owner=records.find(selected);
    if(owner!=records.end() && owner->second.info.kind==OKVR_SURFACE_HUD) {
        for(std::map<MyGUI::Widget*,Record>::const_iterator i=records.begin();i!=records.end();++i)if(i->second.wristAdornment && i->second.visible && i->first->getVisible()) {
            MyGUI::ILayerItem* child=static_cast<MyGUI::ILayerItem*>(i->first)->getLayerItemByPoint(x,y);
            if(child)return dynamic_cast<MyGUI::Widget*>(child);
        }
    }
    MyGUI::ILayerItem* hit=static_cast<MyGUI::ILayerItem*>(selected)->getLayerItemByPoint(x,y);
    return hit?dynamic_cast<MyGUI::Widget*>(hit):0;
}
void unlink(MyGUI::LayerManager* self,MyGUI::Widget* widget) {
    std::map<MyGUI::Widget*,Record>::iterator found=records.find(widget);
    if(found!=records.end() && !reattaching){AcquireSRWLockExclusive(&nodeLock);nodes.erase(found->second.node);ReleaseSRWLockExclusive(&nodeLock);records.erase(found);}
    if(!reattaching)speech.erase(widget);
    if(selected==widget)selected=0;
    unlinkOriginal(self,widget);
}
// The game projects speech through its one flat camera. Keep the place in the
// world it was meant for and lay the text out where it is never clipped.
void (*speechOriginal)(DialogueSpeechBubble*,const Ogre::Vector3&)=0;
void speechPosition(DialogueSpeechBubble* self,const Ogre::Vector3& position) {
    speechOriginal(self,position);
    if(suspended || !self || !self->textBox)return;
    MyGUI::Widget* root=self->textBox;
    while(root->getParent())root=root->getParent();
    speech[root]=position;
    self->setPosition(viewWidth/2,viewHeight/2);
}
// Kenshi lays its windows out for a wide screen and picks font sizes from the
// view. A headset eye is nearly square, which would stretch every window. Give
// the GUI a wide view of its own; each window is captured and shown apart.
void (*resizeOriginal)(MyGUI::RenderManager*,const MyGUI::IntSize&)=0;
void resizeView(MyGUI::RenderManager* self,const MyGUI::IntSize& size) {
    const int native=size.height,height=size.width*9/16;
    if(size.width>=640 && size.height>height+height/8) {
        MyGUI::IRenderTarget* target=dynamic_cast<MyGUI::IRenderTarget*>(self);
        if(target && &size==&self->getViewSize()) {
            const_cast<MyGUI::IntSize&>(size).height=height;
            MyGUI::RenderTargetInfo& info=const_cast<MyGUI::RenderTargetInfo&>(target->getInfo());
            info.pixScaleX=1.f/size.width;info.pixScaleY=1.f/height;info.aspectCoef=float(height)/size.width;
        }
        if(note) {
            char text[160];sprintf_s(text,"Native GUI layout: %dx%d inside a %dx%d eye%s",size.width,size.height,size.width,native,size.height==height?"":" (unchanged; view not writable)");note(text);
        }
    }
    InterlockedExchange(&viewWidth,size.width);InterlockedExchange(&viewHeight,size.height);
    resizeOriginal(self,size);
}
bool endsWith(const std::string& text,const char* suffix) {
    const size_t size=strlen(suffix);return text.size()>=size && text.compare(text.size()-size,size,suffix)==0;
}
MyGUI::Widget* namedChild(MyGUI::Widget* root,const char* suffix) {
    MyGUI::EnumeratorWidgetPtr child=root->getEnumerator();
    while(child.next())if(endsWith(child.current()->getName(),suffix))return child.current();
    return 0;
}
bool childNamed(MyGUI::Widget* root,const char* suffix) {return namedChild(root,suffix)!=0;}
void includeVisible(MyGUI::Widget* widget,MyGUI::IntCoord& rect,bool& populated) {
    if(!widget || !widget->getVisible())return;
    const MyGUI::IntCoord child=widget->getAbsoluteCoord();if(child.width<=0 || child.height<=0)return;
    if(!populated){rect=child;populated=true;return;}
    const int right=std::max(rect.left+rect.width,child.left+child.width),bottom=std::max(rect.top+rect.height,child.top+child.height);
    rect.left=std::min(rect.left,child.left);rect.top=std::min(rect.top,child.top);rect.width=right-rect.left;rect.height=bottom-rect.top;
}
void copyRect(OkvrUiSurfaceInfo& info,const MyGUI::IntCoord& rect,int width,int height) {
    info.x=std::max(0,rect.left);info.y=std::max(0,rect.top);
    info.width=std::max(0,std::min(width,rect.left+rect.width)-info.x);
    info.height=std::max(0,std::min(height,rect.top+rect.height)-info.y);
}
}
bool initializeUiSurfaces(void (*callback)(uint64_t),void (*logger)(const char*)) {
    scope=callback;note=logger;
    HMODULE module=GetModuleHandleW(L"MyGUIEngine_x64.dll");if(!module)return false;
    struct Entry {const char* name;void* hook;void** original;};
    Entry entries[]={
        {"?renderToTarget@LayerNode@MyGUI@@UEAAXPEAVIRenderTarget@2@_N@Z",reinterpret_cast<void*>(render),reinterpret_cast<void**>(&renderOriginal)},
        {"?getWidgetFromPoint@LayerManager@MyGUI@@QEAAPEAVWidget@2@HH@Z",reinterpret_cast<void*>(pick),reinterpret_cast<void**>(&pickOriginal)},
        {"?_unlinkWidget@LayerManager@MyGUI@@EEAAXPEAVWidget@2@@Z",reinterpret_cast<void*>(unlink),reinterpret_cast<void**>(&unlinkOriginal)},
        {"?onResizeView@RenderManager@MyGUI@@MEAAXAEBU?$TSize@H@types@2@@Z",reinterpret_cast<void*>(resizeView),reinterpret_cast<void**>(&resizeOriginal)}
    };
    for(unsigned i=0;i<4;++i) {
        if(*entries[i].original)continue;
        FARPROC address=GetProcAddress(module,entries[i].name);
        if(!address){if(note)note(entries[i].name);return false;}
        if(KenshiLib::AddHook(reinterpret_cast<void*>(address),entries[i].hook,entries[i].original)!=KenshiLib::SUCCESS)return false;
    }
    void (DialogueSpeechBubble::*place)(const Ogre::Vector3&)=&DialogueSpeechBubble::setPosition;
    if(!speechOriginal && KenshiLib::AddHook(KenshiLib::GetRealAddress(place),speechPosition,&speechOriginal)!=KenshiLib::SUCCESS && note)
        note("Speech stays in the flat layout; its placement hook is unavailable");
    return true;
}
void restoreUiSurfaces() {
    MyGUI::LayerManager* layers=MyGUI::LayerManager::getInstancePtr();
    if(layers) {
        ReattachGuard guard;
        for(std::map<MyGUI::Widget*,Record>::iterator i=records.begin();i!=records.end();++i) {
            Record& record=i->second;
            if(record.moved && layers->isExist(record.originalLayer))layers->attachToLayerNode(record.originalLayer,record.widget);
        }
    }
    speech.clear();
    records.clear();AcquireSRWLockExclusive(&nodeLock);nodes.clear();ReleaseSRWLockExclusive(&nodeLock);selected=0;
    AcquireSRWLockExclusive(&snapshotLock);snapshotCount=0;ReleaseSRWLockExclusive(&snapshotLock);
}
void updateUiSurfaces(bool inGame,bool loading,uint64_t pointerTarget,void* inventoryRoot,void* bagRoot,void* tradeRoot,
                      void* const* replaced,unsigned replacedCount) {
    if(!inGame || loading) {if(!suspended)restoreUiSurfaces();suspended=true;return;}
    suspended=false;
    MyGUI::Gui* gui=MyGUI::Gui::getInstancePtr();MyGUI::LayerManager* layers=MyGUI::LayerManager::getInstancePtr();
    MyGUI::RenderManager* render=MyGUI::RenderManager::getInstancePtr();
    if(!gui || !layers || !render)return;
    const MyGUI::IntSize size=render->getViewSize();
    OkvrUiSurfaceInfo next[OKVR_MAX_UI_SURFACES];unsigned count=0;
    std::set<MyGUI::Widget*> seen;std::map<MyGUI::ILayerNode*,uint64_t> nextNodes;
    MyGUI::EnumeratorWidgetPtr roots=gui->getEnumerator();
    while(roots.next()) {
        MyGUI::Widget* root=roots.current();if(!root)continue;seen.insert(root);
        if(!root->getVisible()) {std::map<MyGUI::Widget*,Record>::iterator i=records.find(root);if(i!=records.end())i->second.visible=false;continue;}
        MyGUI::ILayer* layer=root->getLayer();if(!layer)continue;
        const std::string layerName=records.count(root) && records[root].moved?records[root].originalLayer:layer->getName();
        const bool wrist=childNamed(root,"ShortcutsPanel");
        MyGUI::IntCoord rect=root->getAbsoluteCoord();
        // This native layout has a permanently visible, empty viewport root.
        // Only its actual tutorial window and populated hints form a surface.
        MyGUI::Widget* tutorial=namedChild(root,"TutorialWindow");
        MyGUI::Widget* hints=namedChild(root,"TooltipsPanel");
        if(tutorial && hints) {
            bool populated=false;includeVisible(tutorial,rect,populated);
            if(hints->getVisible()) {MyGUI::EnumeratorWidgetPtr children=hints->getEnumerator();while(children.next())includeVisible(children.current(),rect,populated);}
            if(!populated){std::map<MyGUI::Widget*,Record>::iterator i=records.find(root);if(i!=records.end())i->second.visible=false;continue;}
        }
        // The owned InventoryItem layout uses Info, with an ItemImage child.
        // Info also holds actual message windows, which retain independent poses.
        const bool dragImage=layerName=="DragAndDrop" || (layerName=="Info" && childNamed(root,"ItemImage"));
        const std::string suffix="ExtendedStatsButton";
        const std::string rootName=root->getName();
        const bool wristButton=layerName=="MiddleFront" && root->getTypeName()=="Button" && rootName.size()>=suffix.size() && rootName.compare(rootName.size()-suffix.size(),suffix.size(),suffix)==0;
        const bool adornment=layerName=="ToolTip" || dragImage || wristButton;
        const bool fullViewport=rect.left<=0 && rect.top<=0 && rect.width>=size.width && rect.height>=size.height;
        const bool middlePanel=!wrist && !(tutorial && hints) && fullViewport && !endsWith(rootName,"tips") && (layerName=="Middle" || layerName=="Main");
        if(middlePanel) {
            MyGUI::IntCoord bounds;bool populated=false;
            MyGUI::EnumeratorWidgetPtr children=root->getEnumerator();
            while(children.next()) {
                MyGUI::Widget* c=children.current();
                if(!c || !c->getVisible())continue;
                const MyGUI::IntCoord cc=c->getAbsoluteCoord();
                if(cc.width<=0 || cc.height<=0)continue;
                if(cc.left<=0 && cc.top<=0 && cc.width>=size.width && cc.height>=size.height)continue;
                includeVisible(c,bounds,populated);
            }
            if(!populated){std::map<MyGUI::Widget*,Record>::iterator i=records.find(root);if(i!=records.end())i->second.visible=false;continue;}
            rect=bounds;
        }
        const bool window=adornment || wrist || middlePanel || layerName=="Window" || layerName=="Popup" || layerName=="Modal" || layerName=="Overlapped" || layerName=="MiddleFront" || layerName=="Dialog" || layerName=="Info";
        if(!window)continue;
        Record& record=records[root];
        record.wristAdornment=wristButton;
        if(!record.visible || record.name!=root->getName()) {
            record.info.id=nextId++;record.name=root->getName();
            if(note){char text[400];_snprintf_s(text,sizeof(text),_TRUNCATE,"UI surface %llu opened: %s type=%s layer=%s rect=%d,%d,%d,%d adornment=%u",record.info.id,record.name.c_str(),root->getTypeName().c_str(),layerName.c_str(),rect.left,rect.top,rect.width,rect.height,unsigned(adornment));note(text);}
        }
        record.widget=root;record.visible=true;record.info.kind=wrist?OKVR_SURFACE_HUD:dragImage?OKVR_SURFACE_DRAG:adornment?OKVR_SURFACE_ADORNMENT:
            root==inventoryRoot?OKVR_SURFACE_PACK:root==bagRoot?OKVR_SURFACE_BAG:tradeRoot && root==tradeRoot?OKVR_SURFACE_TRADE:OKVR_SURFACE_WINDOW;
        for(unsigned i=0;i<replacedCount;++i)if(root==replaced[i])record.info.kind=OKVR_SURFACE_REPLACED;
        const std::map<MyGUI::Widget*,Ogre::Vector3>::const_iterator spoken=speech.find(root);
        if(spoken!=speech.end()) {
            record.info.kind=OKVR_SURFACE_SPEECH;
            record.info.anchor[0]=spoken->second.x;record.info.anchor[1]=spoken->second.y;record.info.anchor[2]=spoken->second.z;
        }
        record.info.ownerId=wristButton?UINT64_MAX:adornment?pointerTarget:0;
        if((wrist || middlePanel || layerName=="ToolTip" || layerName=="DragAndDrop") && !record.moved && layers->isExist("Window")) {
            record.originalLayer=layerName;ReattachGuard guard;layers->attachToLayerNode("Window",root);record.moved=true;
        }
        record.node=root->getLayerNode();
        if(wrist) {
            int top=size.height;
            MyGUI::EnumeratorWidgetPtr children=root->getEnumerator();
            while(children.next())if(children.current()->getVisible()) {
                const MyGUI::IntCoord child=children.current()->getAbsoluteCoord();
                if(child.top>=size.height*3/5 && child.width>0 && child.height>0)top=std::min(top,child.top);
            }
            rect=MyGUI::IntCoord(0,top,size.width,size.height-top);
        }
        copyRect(record.info,rect,size.width,size.height);
        strncpy_s(record.info.name,record.name.c_str(),_TRUNCATE);
        if(record.node && record.info.width>0 && record.info.height>0 && count<OKVR_MAX_UI_SURFACES) {
            nextNodes[record.node]=record.info.id;next[count++]=record.info;
        }
    }
    for(std::map<MyGUI::Widget*,Record>::iterator i=records.begin();i!=records.end();) {
        if(!seen.count(i->first)){std::map<MyGUI::Widget*,Record>::iterator dead=i++;records.erase(dead);}else ++i;
    }
    uint64_t wristId=0;
    for(unsigned i=0;i<count;++i)if(next[i].kind==OKVR_SURFACE_HUD)wristId=next[i].id;
    for(unsigned i=0;i<count;++i)if(next[i].ownerId==UINT64_MAX)next[i].ownerId=wristId;
    AcquireSRWLockExclusive(&nodeLock);nodes.swap(nextNodes);ReleaseSRWLockExclusive(&nodeLock);
    AcquireSRWLockExclusive(&snapshotLock);snapshotCount=count;memcpy(snapshot,next,count*sizeof(next[0]));ReleaseSRWLockExclusive(&snapshotLock);
}
void readUiSurfaces(OkvrGameState& output) {
    output.uiWidth=unsigned(InterlockedCompareExchange(&viewWidth,0,0));output.uiHeight=unsigned(InterlockedCompareExchange(&viewHeight,0,0));
    AcquireSRWLockShared(&snapshotLock);output.uiSurfaceCount=snapshotCount;memcpy(output.uiSurfaces,snapshot,snapshotCount*sizeof(snapshot[0]));ReleaseSRWLockShared(&snapshotLock);
}
bool matchesUiSurface(uint64_t id,const void* root) {
    if(!id || !root)return false;
    for(auto it=records.begin();it!=records.end();++it)
        if(it->first==root)return it->second.visible && it->second.info.id==id && it->first->getVisible();
    return false;
}
bool selectUiSurface(uint64_t id) {
    selected=0;if(!id)return true;
    for(std::map<MyGUI::Widget*,Record>::iterator i=records.begin();i!=records.end();++i)
        if(i->second.info.id==id && i->second.visible && i->first->getVisible()){selected=i->first;return true;}
    return false;
}
void clearUiSurfaceSelection(){selected=0;}
}
