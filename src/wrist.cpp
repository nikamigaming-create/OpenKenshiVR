// SPDX-License-Identifier: GPL-3.0-or-later
#include "okvr/wrist.hpp"
#include <windows.h>
#include <algorithm>
#include <stdexcept>
#include <string>

namespace okvr {
namespace {
// Opaque, top-down DIB. Use grayscale font smoothing so subpixel fringes
// cannot survive the rotated, binocular projection.
struct Plate {
    HDC dc=CreateCompatibleDC(nullptr);
    HBITMAP bitmap{};
    HFONT font{};
    void* bits{};
    ~Plate(){DeleteDC(dc);DeleteObject(font);DeleteObject(bitmap);}
    void init(int width,int height) {
        BITMAPINFO info{};
        auto& h=info.bmiHeader;
        h.biSize=sizeof(h);h.biWidth=width;h.biHeight=-height;h.biPlanes=1;h.biBitCount=32;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        font=CreateFontW(-56,0,0,0,900,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Bahnschrift");
        if(!dc || !bitmap || !bits || !font || !SelectObject(dc,bitmap) || !SelectObject(dc,font))
            throw std::runtime_error("Cannot create wrist artwork");
        SetBkMode(dc,TRANSPARENT);
        SelectObject(dc,GetStockObject(DC_BRUSH));SelectObject(dc,GetStockObject(NULL_PEN));
    }
    void box(int x,int y,int w,int h,COLORREF color,int radius=0) {
        SetDCBrushColor(dc,color);
        if(radius)RoundRect(dc,x,y,x+w,y+h,radius,radius);
        else Rectangle(dc,x,y,x+w,y+h);
    }
    void label(int x,int y,int w,const std::wstring& text,COLORREF color) {
        RECT rect={x,y,x+w,y+72};SetTextColor(dc,color);
        if(!DrawTextW(dc,text.c_str(),-1,&rect,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS))
            throw std::runtime_error("Cannot draw wrist text");
    }
    // Any size, wrapped if asked. Returns the height the text would need.
    int text(int x,int y,int w,int h,const std::wstring& str,int size,COLORREF color,UINT how=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS) {
        HFONT face=CreateFontW(-size,0,0,0,700,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Bahnschrift");
        const auto old=SelectObject(dc,face);
        RECT rect={x,y,x+w,y+h},need=rect;
        DrawTextW(dc,str.c_str(),-1,&need,(how&~UINT(DT_VCENTER))|DT_NOPREFIX|DT_CALCRECT);
        const int height=need.bottom-need.top;
        if(!(how&DT_CALCRECT)) {
            if((how&DT_WORDBREAK) && (how&DT_VCENTER))rect.top+=std::max(0,(h-height)/2);
            SetTextColor(dc,color);
            DrawTextW(dc,str.c_str(),-1,&rect,how|DT_NOPREFIX);
        }
        SelectObject(dc,old);DeleteObject(face);
        return height;
    }
    // Largest size between the limits whose wrapped text fits the box.
    void fit(int x,int y,int w,int h,const std::wstring& str,int large,int small_,COLORREF color,UINT how) {
        int size=large;
        while(size>small_ && text(x,y,w,h,str,size,color,how|DT_WORDBREAK|DT_CALCRECT)>h)size-=2;
        text(x,y,w,h,str,size,color,how|DT_WORDBREAK|DT_END_ELLIPSIS|DT_EDITCONTROL);
    }
    void disk(int x,int y,int r,COLORREF color) {
        SetDCBrushColor(dc,color);Ellipse(dc,x-r,y-r,x+r,y+r);
    }
    void stroke(int x,int y,int x1,int y1,int width,COLORREF color) {
        const auto pen=CreatePen(PS_SOLID,width,color);
        const auto old=SelectObject(dc,pen);
        MoveToEx(dc,x,y,nullptr);LineTo(dc,x1,y1);
        SelectObject(dc,old);DeleteObject(pen);
    }
};
constexpr COLORREF iron=RGB(39,33,27),sand=RGB(230,213,174),amber=RGB(226,171,92),
    rim=RGB(130,103,69),shadow=RGB(22,19,16),mint=RGB(116,218,187),red=RGB(221,101,67);
std::wstring wide(const char* raw) {
    const int n=MultiByteToWideChar(CP_UTF8,0,raw,-1,nullptr,0);
    if(n<2)return {};
    std::wstring out(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,0,raw,-1,&out[0],n);
    out.resize(size_t(n)-1);
    return out;
}
// Keep scratches and stains stationary during page changes, hover and
// updates to the needles. The mottling tile is built only once.
class Wear {
    std::array<int8_t,256*256> map{};
    static int hash(unsigned x,unsigned y) {
        unsigned n=x*0x1f1f1f1fu+y*0x6c8e9cf5u;
        n=(n^(n>>16))*0x45d9f3bu;
        return int((n^(n>>16))&255)-128;
    }
public:
    Wear() {
        for(int y=0;y<256;++y)for(int x=0;x<256;++x) {
            int grit=hash(x,y)/9;
            for(int span:{4,16,64}) {
                const int i=x/span,j=y/span,n=256/span,u=x%span,v=y%span;
                auto row=[&](int k){return (hash(i,k)*(span-u)+hash((i+1)%n,k)*u)/span;};
                grit+=(row(j)*(span-v)+row((j+1)%n)*v)/(span*6);
            }
            map[y*256+x]=int8_t(grit);
        }
    }
    int operator()(int x,int y)const{return map[(y&255)*256+(x&255)];}
};
void scuffs(Plate& p,int x,int y,int radius,int seed) {
    for(int i=0;i<32;++i) {
        const float a=(seed+i*13)*.77f;
        const float r=float(radius-(i*17+seed)%22);
        const int u=x+int(r*std::sin(a)),v=y+int(r*std::cos(a));
        p.stroke(u,v,u+int((5+i%8)*std::cos(a)),v-int((5+i%8)*std::sin(a)),2+i%4,
            i%3?RGB(84,71,53):RGB(166,147,113));
    }
}
void leather(Plate& p,const WristState& s) {
    p.box(0,0,wristWidth,wristHeight,RGB(83,55,40));
    for(int i=0;i<50;++i) {
        const int x=(59*i)%939,y=(211*i)%859;
        p.stroke(x,y,x+10+i%35,y+7,2+i%3,RGB(110,82,59));
    }
    for(int side:{-1,1}) {
        auto y=[&](int x){return 214+side*int(159+40*std::cos((x-255)*.014f));};
        for(int x=0;x<960;x+=12) {
            p.stroke(x,y(x),x+12,y(x+12),26,iron);
            p.stroke(x,y(x),x+12,y(x+12),14,rim);
        }
    }
    for(int y:{17,412,450,845}) {
        p.box(0,y-11,960,22,iron);
        for(int x=0;x<960;x+=39)p.stroke(x,y,x+18,y+(x%7-3),5,RGB(172,141,103));
    }
    for(int i=0;i<2;++i) {
        const int x=i?705:255,y=214,value=i?s.hunger:s.blood;
        const unsigned key=i?Squad:Body;
        const float fraction=value<0?0.f:std::min(1.f,value/(i?300.f:100.f));
        const auto color=i?amber:red;
        p.disk(x,y+7,207,shadow);p.disk(x,y,202,rim);
        p.disk(x,y,189,s.hover==key?mint:RGB(174,148,107));p.disk(x,y,180,iron);
        scuffs(p,x,y,200,12+i);
        for(int j=0;j<=24;++j){
            const float angle=-2.1f+4.2f*j/24;
            const float a=std::sin(angle),b=-std::cos(angle);
            p.stroke(x+int(a*158),y+int(b*158),x+int(a*133),y+int(b*133),j%4?6:10,sand);
            if(value>=0 && j<=24*fraction)p.stroke(x+int(a*99),y+int(b*99),x+int(a*123),y+int(b*123),14,color);
        }
        if(value>=0 && !s.inspect) {
            const float angle=-2.1f+4.2f*fraction;
            p.stroke(x,y,x+int(140*std::sin(angle)),y-int(140*std::cos(angle)),12,sand);
            p.disk(x,y,23,rim);p.disk(x,y,13,amber);
        } else p.label(x-130,y-42,260,value<0?L"--":std::to_wstring(value),sand);
        p.label(x-139,y+54,278,s.hover==key?(i?L"SQUAD":L"BODY"):(i?L"FOOD":L"BLOOD"),s.hover==key?mint:color);
        for(int j:{-1,1}) {
            p.disk(x+187*j,y,11,shadow);p.disk(x+187*j,y,9,rim);
            p.stroke(x+187*j-5,y-4*j,x+187*j+5,y+4*j,4,iron);
        }
    }
    const unsigned keys[]={Recall,OKVR_PACK,Guide,OKVR_PAUSE};
    const wchar_t* labels[]={L"HOME",L"PACK",L"BOOK",s.paused?L"PLAY":L"PAUSE"};
    for(int i=0;i<4;++i) {
        const int x=keyLeft(i)+keyWidth/2;
        const bool hot=s.hover==keys[i],down=s.down==keys[i];
        const bool on=i==1?s.pack:i==2?s.guide:i==3 && s.paused;
        const auto face=down?mint:hot?sand:on?mint:RGB(183,148,92);
        const int y=606+(down?8:0);
        p.disk(x,615,111,shadow);p.disk(x,y,109,rim);p.disk(x,y,99,hot?mint:RGB(164,137,98));
        p.disk(x,y,91,iron);p.disk(x,y,84,face);
        scuffs(p,x,y,107,15*i);
        if(!i){
            p.disk(x,y,60,iron);p.disk(x,y,45,face);
            p.stroke(x-34,y+34,x+34,y-34,17,iron);p.disk(x,y,12,iron);
        } else if(i==1){
            p.box(x-25,y-55,50,40,iron,14);p.box(x-13,y-44,26,18,face);
            p.box(x-54,y-35,108,83,iron,16);p.box(x-42,y-23,84,58,face,8);
            p.box(x-42,y-6,84,11,iron);p.box(x-9,y-12,18,26,iron);
        } else if(i==2){
            for(int side:{-1,1}) {
                p.stroke(x,y+43,x+side*53,y+30,11,iron);
                p.stroke(x,y-31,x+side*53,y-44,11,iron);
                p.stroke(x+side*53,y-44,x+side*53,y+30,11,iron);
            }
            p.stroke(x,y+43,x,y-31,11,iron);
        } else {
            for(int sign:{-1,1}){
                p.stroke(x-39,y+sign*49,x+39,y+sign*49,12,iron);
                p.stroke(x-36,y+sign*47,x+36,y-sign*47,12,iron);
            }
        }
        p.label(x-112,721,224,labels[i],hot?mint:sand);
    }
}
// Cats are counted the way the game writes them.
std::wstring cats(int value) {
    auto digits=std::to_wstring(std::abs(value));
    for(int i=int(digits.size())-3;i>0;i-=3)digits.insert(size_t(i),1,L',');
    return (value<0?L"-c.":L"c.")+digits;
}
const wchar_t* tradeWord(const TradeNote& t) {
    const bool take=t.mode==OKVR_TRADE_TAKE;
    switch(t.result) {
    case OKVR_TRADE_DONE:return t.paid?(take?L"Bought":L"Sold"):(take?L"Taken":L"Handed over");
    case 1:return L"Too far away";
    case 2:return L"No room for it";
    case 3:return L"You can't afford that";
    case 4:return L"They can't afford that";
    case 5:return L"You can't wear that";
    case 6:return L"It doesn't belong there";
    case 7:return L"It is locked";
    case 8:return L"You were seen stealing";
    case 9:return L"They know it is stolen";
    case 12:return L"That is already yours";
    case 13:return L"They are awake";
    case 14:return L"Only smugglers buy that";
    case 15:return L"Illegal goods";
    case 16:return L"They won't buy uniforms";
    case 17:return L"Empty it first";
    case OKVR_TRADE_STOLEN:return L"Stolen: use the full menu";
    case OKVR_TRADE_OPEN_BAG:return L"Open the backpack first";
    }
    return L"It moved. Try again";
}
void lining(Plate& p,const WristState& s) {
    const PackLayout& pack=*s.lining;
    const TradeNote* trade=s.trade.get();
    const bool stock=pack.stock;
    const auto& state=pack.state;
    auto stamp=[&](int x,int y,int w,int h,const std::wstring& str,COLORREF color) {
        struct FontGuard {
            HDC dc;HFONT font;HGDIOBJ prev;
            FontGuard(HDC d,HFONT f):dc(d),font(f),prev(f?SelectObject(d,f):nullptr){}
            ~FontGuard(){if(font){SelectObject(dc,prev);DeleteObject(font);}}
        } guard(p.dc,CreateFontW(-h,0,0,0,800,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Bahnschrift"));
        p.label(x,y-36,w,str,color);
    };
    auto name=[&](const OkvrPackSection& part) {
        if(part.bag)return std::wstring(L"BACKPACK");
        if(!part.equipped && stock && pack.pages>1)return L"SHELF "+std::to_wstring(pack.page+1)+L" OF "+std::to_wstring(pack.pages);
        if(!part.equipped && stock && trade)return wide(trade->title.c_str());
        if(!part.equipped)return std::wstring(L"INVENTORY");
        if(!std::strcmp(part.name,"hip"))return std::wstring(L"WEAPON II");
        if(!std::strcmp(part.name,"back"))return std::wstring(L"WEAPON I");
        if(!std::strcmp(part.name,"backpack_attach"))return std::wstring(L"PACK");
        if(!std::strcmp(part.name,"legs"))return std::wstring(L"PANTS");
        auto text=wide(part.name);
        for(auto& c:text)if(c>=L'a' && c<=L'z')c-=L'a'-L'A';
        return text;
    };
    p.box(0,0,packWidth,packHeight,stock?RGB(82,40,33):RGB(96,66,44));
    p.box(packSpine,0,900,1120,stock?RGB(74,36,30):RGB(84,62,43));
    for(int j=0;j<90;++j) {
        const int x=127*j%1551,y=379*j%1111;
        p.stroke(x,y,x+17+j%43,y+2+j%13,1+j%7,j%2?RGB(128,89,54):RGB(62,46,33));
    }
    for(int x:{26,663,755,1572})for(int i=15;i<1100;i+=24)p.stroke(x,i,x+1,i+13,3,rim);
    auto dimensions=[](int w,int h){return std::to_wstring(w)+L" \u00d7 "+std::to_wstring(h);};
    for(const auto& bay:pack.bays) {
        const auto& part=state.sections[bay.section];
        const auto r=bay.bounds;
        const int n=bay.pitch;
        if(r.x>packSpine) {
            stamp(747,49,589,48,stock?name(part):name(part)+L"   "+dimensions(part.width,part.height),sand);
        } else if(!part.equipped)stamp(38,49,607,46,name(part)+L"   "+dimensions(part.width,part.height),sand);
        else stamp(r.x-8,r.y-30,r.w+16,35,name(part),part.enabled?sand:rim);
        p.box(r.x-9,r.y-9,r.w+18,r.h+18,shadow,18);
        p.box(r.x,r.y,r.w,r.h,!part.enabled?RGB(48,37,30):stock?RGB(92,50,40):RGB(83,71,52));
        // Faded seam intersections mark exact cells on the lining. Worn
        // cloth still shows between the contents and the wall of each well.
        for(int i=0;i<7;++i) {
            const int a=26+i*6;
            p.box(r.x+i*2,r.y+i*2,r.w-i*4,3,RGB(a,a-4,a-10));
            p.box(r.x+i*2,r.y+i*2,3,r.h-i*4,RGB(a,a-4,a-10));
        }
        for(int y=r.y;y<=r.y+r.h;y+=n) {
            if(y>r.y && y<r.y+r.h) {
                p.stroke(r.x,y,r.x+r.w,y,5,RGB(45,37,26));
                p.stroke(r.x,y+3,r.x+r.w,y+3,2,rim);
            }
            for(int x=r.x;x<=r.x+r.w;x+=n) {
                if(y==r.y && x>r.x && x<r.x+r.w) {
                    p.stroke(x,r.y,x,r.y+r.h,5,RGB(45,37,26));
                    p.stroke(x+3,r.y,x+3,r.y+r.h,2,rim);
                }
                if(n>=38) {
                    p.stroke(x-6,y-5,x+6,y+5,3,RGB(152,126,86));
                    p.stroke(x-6,y+5,x+6,y-5,3,RGB(126,107,81));
                }
            }
        }
        if(!part.enabled)stamp(r.x,r.y+r.h/2,r.w,32,L"LOCKED",rim);
    }
    const bool offered=trade && trade->paid && s.item>=0 && unsigned(s.item)<state.itemCount &&
        (stock?trade->revision==state.revision && unsigned(s.item)<trade->price.size():
               trade->offerRevision==state.revision && unsigned(s.item)<trade->offer.size());
    const int asked=offered?(stock?trade->price:trade->offer)[s.item]:0;
    // A lid without pockets carries the bill of sale.
    if(stock && trade && std::none_of(pack.bays.begin(),pack.bays.end(),[](const PackBay& b){return b.bounds.x<packSpine;})) {
        constexpr COLORREF card=RGB(218,196,152),dark=RGB(48,36,24),rust=RGB(126,52,30),dim=RGB(112,90,62);
        p.box(62,96,570,816,RGB(38,24,18),26);
        p.box(54,86,570,816,card,26);
        p.box(76,196,526,5,dim);p.box(76,640,526,5,dim);
        p.fit(82,104,514,84,wide(trade->title.c_str()),62,34,rust,DT_VCENTER);
        Lot lot=s.lot;
        const bool mine=!lot.name.empty();
        if(!mine && s.item>=0 && unsigned(s.item)<state.itemCount) {
            const auto& it=state.items[s.item];
            lot={it.name,it.width,it.height,it.quantity,offered?asked:-1};
        }
        if(!lot.name.empty()) {
            p.fit(82,222,514,170,wide(lot.name.c_str()),58,34,dark,DT_VCENTER);
            std::wstring size=dimensions(lot.width,lot.height);
            if(lot.quantity>1)size=std::to_wstring(lot.quantity)+(mine?L" yours   ":L" here   ")+size;
            p.text(82,398,514,60,size,42,dim);
            if(lot.price>=0)p.text(82,474,514,120,cats(lot.price),96,!mine && lot.price>trade->myMoney?rust:dark);
            else if(!trade->paid)p.text(82,490,514,80,mine?L"Yours to give":L"Free to take",52,dark);
        } else {
            p.fit(82,232,514,360,trade->paid?L"Carry goods from one side to the other to buy or sell.":
                L"Carry goods from one side to the other.",50,34,dim,DT_VCENTER);
        }
        if(trade->serial)p.fit(82,662,514,70,tradeWord(*trade),46,28,trade->result?rust:RGB(66,96,62),DT_VCENTER);
        if(trade->paid) {
            p.text(82,752,514,56,L"You    "+cats(trade->myMoney),44,dark);
            p.text(82,816,514,56,L"They   "+cats(trade->theirMoney),44,dim);
        }
    }
    if(pack.pages>1) {
        const bool hot=s.hover==Next && pack.lifted<0;
        p.box(355,966,292,67,hot?amber:RGB(123,97,64),18);
        stamp(355,999,292,39,stock?L"NEXT  >":pack.page+1==pack.pages?L"BAG  >":pack.page+2==pack.pages?L"GEAR  >":L"NEXT  >",hot?iron:sand);
    }
    if(pack.lifted<0)stamp(355,1070,292,34,L"FULL MENU",s.hover==Unpack?amber:sand);
    else if(pack.pages>1)stamp(355,1070,292,34,L"AIM TO TURN",amber);
    if(stock)p.box(1351,16,211,64,s.hover==Stow?amber:RGB(128,84,51),18);
    else p.box(1351,16,211,64,s.hover==Stow?amber:RGB(128,84,51),18);
    stamp(1351,48,211,45,stock?L"CLOSE":L"STOW",s.hover==Stow?iron:sand);
    if(state.overflow || !state.sectionCount) {
        stamp(776,530,774,46,state.overflow?L"Use full menu":L"Pack unavailable",sand);
    } else if(s.receiving) {
        stamp(766,1056,804,48,trade && trade->paid?(stock?L"LET GO TO SELL":L"LET GO TO BUY"):L"LET GO TO HAND OVER",mint);
    } else if(s.item>=0 && unsigned(s.item)<state.itemCount) {
        const auto& it=state.items[s.item];
        auto label=wide(it.name);
        if(it.quantity>1)label+=L"  ("+std::to_wstring(it.quantity)+L")";
        const bool held=pack.lifted>=0;
        stamp(766,1055,528,50,label,sand);
        std::wstring feedback=offered?cats(asked):dimensions(it.width,it.height);
        if(held) {
            const wchar_t* names[]={L"FITS",L"RETURN",L"NO ROOM",L"WRONG SLOT",L"BLOCKED",L"FULL",L"LOCKED",L"STACK",L"IN HAND"};
            const unsigned fitIdx=unsigned(s.fit)<9?unsigned(s.fit):4u;
            if(!offered || (s.fit!=okvr_pack::Fits && s.fit!=okvr_pack::InHand))feedback=s.hover==Next?L"TURNING":names[fitIdx];
        }
        const auto color=!held || s.hover==Next || s.fit==okvr_pack::Unchanged ||
            s.fit==okvr_pack::InHand?amber:okvr_pack::allowed(s.fit)?mint:red;
        stamp(1296,1055,270,44,feedback,color);
    } else stamp(776,1056,774,40,trade?L"Carry goods across to trade":L"Hold trigger to lift an item",sand);
    // The unmeshed strip between the two leaves stores the ten stamps
    // sampled by the physical tally tabs, even while the pile is in hand.
    p.box(689,0,38,680,RGB(46,34,23));
    for(int i=0;i<10;++i)stamp(690,34+i*66,36,51,std::to_wstring(i),RGB(255,226,167));
}
constexpr COLORREF ink=RGB(48,36,24),oxide=RGB(126,52,30),sheet=RGB(218,196,152),
    faded=RGB(112,90,62),moss=RGB(66,96,62),wash=RGB(196,170,124);
void gauge(Plate& p,int x,int y,int w,int h,float value,COLORREF color) {
    p.box(x,y,w,h,RGB(172,146,104),h);
    const int fill=int(w*std::clamp(value,0.f,1.f));
    if(fill>h/2)p.box(x,y,std::max(fill,h),h,color,h);
}
void skillPage(Plate& p,const WristState& s) {
    p.text(46,36,620,72,L"Skills",56,ink);
    p.text(771,36,380,72,s.roster?wide(s.roster->ownerName):std::wstring(),46,ink);
    const unsigned count=s.roster?std::min(s.roster->skillCount,skillRows):0;
    if(!count)p.text(46,300,620,80,L"No record yet",44,faded);
    for(unsigned i=0;i<count;++i) {
        const auto& skill=s.roster->skills[i];
        const int x=i<14?46:771,y=150+int(i%14)*43;
        const bool lower=skill.current<skill.base,higher=skill.current>skill.base;
        p.text(x,y,330,42,wide(skill.name),31,ink);
        gauge(p,x+338,y+14,190,15,skill.current/100.f,skill.current>=60?moss:skill.current>=25?RGB(148,110,42):faded);
        p.text(x+538,y,78,42,std::to_wstring(skill.current),33,lower?oxide:higher?moss:ink,DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
    }
}
void squadPage(Plate& p,const WristState& s) {
    const unsigned all=s.roster?std::min(s.roster->memberCount,OKVR_SQUAD):0,shown=s.membersShown();
    p.text(46,36,380,72,L"Squad",56,ink);
    p.text(771,36,390,72,std::to_wstring(all)+(all==1?L" traveller":L" travellers"),42,faded);
    if(all>squadRows) {
        if(s.hover==More)p.box(436,42,250,66,oxide,20);
        p.text(436,38,250,72,L"MORE  >",42,s.hover==More?sand:oxide,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
    }
    for(unsigned i=0;i<shown;++i) {
        const auto& member=s.roster->members[s.spread*squadRows+i];
        const auto box=memberBox(i);
        const bool hot=s.hover==unsigned(Member)+i,self=okvr_pack::same(member.key,s.roster->owner);
        p.box(box.x,box.y,box.w,box.h,hot?oxide:self?wash:RGB(208,185,140),18);
        if(self)p.box(box.x,box.y+10,9,box.h-20,moss,8);
        const auto tint=hot?sand:member.dead?faded:ink;
        p.text(box.x+24,box.y+4,400,52,wide(member.name),39,tint);
        const std::wstring status=member.dead?L"DEAD":member.down?L"DOWN":self?L"YOU":member.hunger>=0 && member.hunger<200?L"HUNGRY":L"";
        p.text(box.x+430,box.y+4,174,52,status,31,hot?sand:member.dead || member.down?oxide:moss,DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
        if(member.blood>=0)gauge(p,box.x+24,box.y+60,360,17,member.blood/100.f,member.blood<50?oxide:RGB(158,66,42));
        if(member.hunger>=0)gauge(p,box.x+404,box.y+60,200,17,member.hunger/300.f,RGB(176,128,52));
    }
    if(!shown)p.text(46,300,620,80,L"Nobody here yet",44,faded);
}
void timePage(Plate& p,const WristState& s) {
    p.text(46,36,620,72,L"Time",56,ink);
    p.text(771,36,380,72,L"The road",56,ink);
    const unsigned keys[]={OKVR_PAUSE,Speed1,Speed2,Speed5};
    const wchar_t* names[]={s.paused?L"Resume":L"Pause",L"Walk with time",L"Hurry",L"Let days pass"};
    const wchar_t* marks[]={L"II",L"x1",L"x2",L"x5"};
    for(unsigned i=0;i<4;++i) {
        const auto box=timeBox(i);
        const bool hot=s.hover==keys[i],on=i?(!s.paused && s.speed==(i==1?1u:i==2?2u:5u)):s.paused;
        p.box(box.x,box.y,box.w,box.h,hot?oxide:on?wash:RGB(208,185,140),30);
        p.disk(box.x+76,box.y+box.h/2,46,on?moss:rim);
        p.text(box.x+30,box.y+30,92,70,i?marks[i]:s.paused?L">":marks[0],42,sand,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
        p.text(box.x+150,box.y,440,box.h,names[i],46,hot?sand:ink);
    }
    const auto* r=s.roster.get();
    const std::wstring lines[][2]={
        {L"Day",r && r->day>=0?std::to_wstring(r->day):L"--"},
        {L"Hour",r && r->minute>=0?std::to_wstring(r->minute/60)+(r->minute%60<10?L":0":L":")+std::to_wstring(r->minute%60):L"--"},
        {L"Cats",r && r->money>=0?std::to_wstring(r->money):L"--"},
        {L"Pace",s.paused?L"Held":s.speed?L"x"+std::to_wstring(s.speed):L"--"}};
    for(int i=0;i<4;++i) {
        const int y=170+148*i;
        p.text(780,y,260,100,lines[i][0],44,faded);
        p.text(1000,y,386,100,lines[i][1],62,ink,DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
        p.stroke(780,y+112,1386,y+112,3,rim);
    }
}
void helpPage(Plate& p) {
    p.text(46,36,620,72,L"What you carry",52,ink);
    p.text(771,36,380,72,L"Your hands",52,ink);
    const wchar_t* left[]={L"PACK",L"Reach over a shoulder, grip, and pull.",
        L"ITEMS",L"Hold the trigger to lift. Let go where it fits.",
        L"JOURNAL",L"Grip at your chest and pull, or press Y.",
        L"SLATE",L"Talk and orders. Grip it to bring it closer."};
    const wchar_t* right[]={L"USE",L"Point at someone or something, right A.",
        L"MOVE A PAGE",L"Grip to hold, let go to pin. Stick resizes.",
        L"CARRY",L"While gripping, tap A or X to bring it along.",
        L"LOST IT?",L"HOME on the inner cuff gathers everything."};
    for(int side=0;side<2;++side)for(int i=0;i<4;++i) {
        const int x=side?771:46,y=150+i*150;
        const auto* text=(side?right:left)+2*i;
        p.text(x,y,620,42,text[0],31,oxide);
        p.fit(x,y+42,612,96,text[1],38,28,ink,0);
    }
}
void board(Plate& p,const WristState& s) {
    const auto& sheetOf=*s.slate;
    const auto& state=sheetOf.state;
    p.box(0,0,slateWidth,slateHeight,sheet);
    for(int j=0;j<70;++j) {
        const int x=(173*j+31)%slateWidth,y=(j*311+97)%slateHeight;
        p.disk(x,y,2+j%7,RGB(196,170,127));
    }
    for(int i=0;i<22;++i) {
        const auto shade=RGB(164+2*i,140+2*i,98+2*i);
        p.box(0,i,slateWidth,1,shade);p.box(0,slateHeight-1-i,slateWidth,1,shade);
        p.box(i,0,1,slateHeight,shade);p.box(slateWidth-1-i,0,1,slateHeight,shade);
    }
    const auto close=sheetOf.close();
    p.text(56,28,close.w?1060:1290,78,wide(state.title),60,oxide);
    p.box(52,112,1296,6,rim);
    if(close.w) {
        const bool hot=s.hover>OKVR_SLATE_LINES;
        p.box(close.x,close.y,close.w,close.h,hot?oxide:wash,24);
        p.text(close.x,close.y,close.w,close.h,L"PUT AWAY",36,hot?sand:oxide,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
    }
    const auto body=sheetOf.body();
    if(body.w)p.fit(body.x+6,body.y,body.w-12,body.h,wide(state.body),50,32,ink,DT_VCENTER);
    for(unsigned i=0;i<sheetOf.count();++i) {
        const auto box=sheetOf.line(i);
        const bool hot=s.hover==i+1;
        p.box(box.x,box.y,box.w,box.h,hot?oxide:RGB(204,180,134),22);
        p.box(box.x,box.y+12,8,box.h-24,hot?amber:rim,8);
        p.fit(box.x+32,box.y+4,box.w-52,box.h-8,wide(state.lines[i]),sheetOf.talk()?50:62,28,hot?sand:ink,DT_VCENTER);
    }
}
void guide(Plate& p,const WristState& s) {
    p.box(0,0,bookWidth,bookHeight,sheet);
    for(int i=0;i<15;++i) {
        const auto shade=RGB(135+5*i,116+5*i,85+4*i);
        p.box(690+2*i,0,2,bookHeight,RGB(205-5*i,182-5*i,144-4*i));
        p.box(720+2*i,0,2,bookHeight,shade);
        for(int x:{i,bookWidth-1-i})p.box(x,0,1,bookHeight,shade);
        for(int y:{i,bookHeight-1-i})p.box(0,y,bookWidth,1,shade);
    }
    for(int j=0;j<54;++j) {
        const int x=(159*j+5)%bookWidth,y=(j*277+57)%bookHeight;
        p.disk(x,y,2+j%6,RGB(182,155,113));
    }
    for(int x:{30,746}){
        p.box(x,135,655,6,rim);p.box(x,758,655,6,rim);
        for(int y:{38,910})p.disk(x+14,y,9,rim);
    }
    p.label(1175,36,235,L"STOW",s.hover==Stow?iron:oxide);
    const auto value=[](int v){return v<0?std::wstring(L"--"):std::to_wstring(v);};
    if(s.page==0){
        p.label(34,36,647,L"Field notes",ink);
        p.label(754,36,390,L"Vitals",ink);
        // Illustrated condition sheet. The native left side appears to
        // the reader's right, as on a front-facing anatomical plate.
        p.disk(357,227,55,ink);p.disk(357,227,48,sheet);
        p.stroke(357,280,357,477,10,ink);
        for(int sign:{-1,1}) {
            const int arm=sign>0?0:1,leg=arm+2;
            const int x=357+sign*85;
            auto limb=[&](int id){return s.limbs[id]>=0 && s.limbs[id]<65?oxide:ink;};
            p.stroke(357,285,x,303,11,ink);
            p.stroke(x,303,x+sign*50,459,24,limb(arm));
            p.stroke(x,303,357+sign*44,486,7,ink);
            for(int j=0;j<5;++j)p.stroke(357,320+j*23,357+sign*(68-5*j),312+j*23,5,ink);
            p.stroke(357,486,357+sign*44,486,13,ink);
            p.stroke(357+sign*44,486,x,685,29,limb(leg));
            p.stroke(x,685,x+sign*27,685,14,ink);
            for(int id:{arm,leg}){
                const int y=id==arm?385:585;
                p.label(sign>0?492:30,y-38,190,value(s.limbs[id])+(s.limbs[id]>=0?L"%":L""),limb(id));
            }
        }
        for(int i=0;i<2;++i){
            int y=305+i*248,v=i?s.hunger:s.blood;
            p.disk(893,y,81,rim);p.disk(893,y,72,ink);
            const float a=-2.1f+4.2f*std::clamp(v/(i?300.f:100.f),0.f,1.f);
            if(v>=0)p.stroke(893,y,893+int(58*std::sin(a)),y-int(58*std::cos(a)),9,sand);
            p.disk(893,y,10,amber);
            p.label(986,y-36,390,(i?L"Food  ":L"Blood  ")+value(v)+(i?L"":L"%"),ink);
        }
        p.label(760,660,635,s.paused?L"Time paused":L"Time running",oxide);
    } else if(s.page==RigPage) {
        p.label(32,36,650,L"Your rig",ink);
        p.label(755,36,390,L"Desk",ink);
        const wchar_t* ranges[]={L"Near",L"Mid",L"Far"};
        const wchar_t* levels[]={L"Low",L"Mid",L"High"};
        const std::wstring labels[]={s.arms&1?L"Left cuff   ON":L"Left cuff   OFF",
            s.arms&2?L"Right cuff   ON":L"Right cuff   OFF",s.carried?L"Pin book":L"Carry book",
            std::wstring(L"Reach    ")+ranges[s.reach<3?s.reach:1u],std::wstring(L"Height    ")+levels[s.height<3?s.height:1u],L"Recall windows"};
        for(int i=0;i<6;++i) {
            const unsigned keys[]={ArmLeft,ArmRight,Carry,Reach,Height,Recall};
            int x=i<3?50:775,y=166+188*(i%3);
            if(s.hover==keys[i])p.box(x,y+20,612,144,oxide,40);
            p.label(x,y+55,612,labels[i],s.hover==keys[i]?sand:ink);
            p.stroke(x+60,y+171,x+552,y+171,3,rim);
        }
    } else if(s.page==SkillPage)skillPage(p,s);
    else if(s.page==SquadPage)squadPage(p,s);
    else if(s.page==TimePage)timePage(p,s);
    else helpPage(p);
    const unsigned keys[]={Previous,OKVR_STATS,OKVR_HUD,Next};
    const wchar_t* names[]={L"<  BACK",L"STATS",L"HUD",L"NEXT  >"};
    for(int i=0;i<4;++i){
        int x=i<2?(i?449:50):(i==2?742:1010);
        int w=i==1 || i==2?249:375;
        if(s.hover==keys[i])p.box(x,805,w,85,oxide,20);
        p.label(x,810,w,names[i],s.hover==keys[i]?sand:oxide);
    }
}
}
std::vector<uint32_t> paintWrist(const WristState& s) {
    const int width=artWidth(s),height=artHeight(s);
    Plate p;p.init(width,height);
    if(s.slate)board(p,s);else if(s.lining)lining(p,s);else if(s.book)guide(p,s);else leather(p,s);
    GdiFlush();
    auto pixels=static_cast<const uint32_t*>(p.bits);
    std::vector<uint32_t> rgba(width*height);
    static const Wear wear;
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        const int i=y*width+x;
        const int material=wear(x,y)+wear(x/3+71,y/3+22)/2;
        const int grain=s.lining?material/3+((x+2*y)%6<3?4:-4):s.book || s.slate?material/2:material;
        const int light=s.lining?256-s.lining->shade[(y/4)*(packWidth/4)+x/4]:256;
        auto channel=[&](unsigned shift){return uint32_t(std::clamp((int((pixels[i]>>shift)&255)+grain)*light/256,0,255));};
        rgba[i]=0xff000000u|(channel(0)<<16)|(channel(8)<<8)|channel(16);
    }
    return rgba;
}
}
