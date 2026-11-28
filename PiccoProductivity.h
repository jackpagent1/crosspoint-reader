#pragma once

#include <Arduino.h>
#include <HalStorage.h>
#include <Memory.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "activities/UiListActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

// Native experimental productivity activity for CrossPoint 2.1.
// All user files are isolated from the reader's own database.
class PiccoProductivity final : public UiListActivity {
  enum class Page { Home, Tasks, Task, Cards, Focus, News, Article, Days, Day };
  Page page = Page::Home;
  struct Row { std::string label, value; };
  std::vector<Row> rows;
  std::vector<freeink::ui::ListItem> items;
  std::vector<std::string> tasks, cards, news, lessons;
  std::string title = "Productivity", notice;
  int selectedTask = 0, card = 0, article = 0, day = 0;
  bool revealed = false, running = false, isBreak = false;
  unsigned known = 0, missed = 0, sessions = 0;
  unsigned workMinutes = 25, breakMinutes = 5;
  uint32_t remaining = 25 * 60000UL, started = 0, lastShown = 0;
  static constexpr const char* root = "/picco-productivity";
  static std::string path(const char* file) { return std::string(root) + "/" + file; }
  static std::string clean(std::string s) {
    for (auto& c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return s;
  }
  static std::vector<std::string> load(const char* file) {
    std::string data; std::vector<std::string> result;
    if (!Storage.readFileToString("PICCO", path(file), 32768, data)) return result;
    size_t pos = 0;
    while (pos < data.size() && result.size() < 120) {
      auto end = data.find('\n', pos);
      if (end == std::string::npos) end = data.size();
      auto line = data.substr(pos, end - pos);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty() && line.size() <= 1024) result.push_back(std::move(line));
      pos = end + 1;
    }
    return result;
  }
  bool save(const char* file, const std::vector<std::string>& data) {
    const auto dst = path(file); const auto tmp = dst + ".tmp";
    if (!Storage.ensureDirectoryExists(root)) return false;
    HalFile f;
    if (!Storage.openFileForWrite("PICCO", tmp, f)) return false;
    bool ok = true;
    for (const auto& line : data) {
      if (f.write(line.data(), line.size()) != line.size() || f.write(uint8_t('\n')) != 1) { ok = false; break; }
    }
    ok = f.close() && ok;
    if (ok) ok = Storage.replaceFile(tmp.c_str(), dst.c_str());
    if (!ok) Storage.remove(tmp.c_str());
    return ok;
  }
  static std::string field(const std::string& s, unsigned index) {
    size_t start = 0;
    while (index--) { auto p = s.find('\t', start); if (p == std::string::npos) return {}; start = p + 1; }
    return s.substr(start, s.find('\t', start) == std::string::npos ? std::string::npos : s.find('\t', start) - start);
  }
  void add(std::string label, std::string value = {}) { rows.push_back({std::move(label), std::move(value)}); }
  uint32_t left() const { if (!running) return remaining; auto elapsed = uint32_t(millis() - started); return elapsed >= remaining ? 0 : remaining - elapsed; }
  std::string clockText() const { char buf[24]; auto sec = (left()+999)/1000; snprintf(buf,sizeof(buf),"%02lu:%02lu",(unsigned long)(sec/60),(unsigned long)(sec%60)); return buf; }
  void refresh() {
    rows.clear();
    switch (page) {
      case Page::Home:
        title="Productivity"; add("Tasks", "Manage"); add("Flashcards", "Review"); add("Focus", "Pomodoro"); add("News", "Offline"); add("Timetable", "A–F"); add("Device settings"); break;
      case Page::Tasks:
        title="Tasks"; add("New task");
        for (const auto& t:tasks) add(field(t,1), field(t,0)=="1"?"Done":"Open");
        break;
      case Page::Task:
        title="Task"; if (selectedTask >= int(tasks.size())) { page=Page::Tasks; refresh(); return; }
        add(field(tasks[selectedTask],1)); add(field(tasks[selectedTask],0)=="1"?"Mark incomplete":"Complete"); add("Edit title"); add("Delete task"); break;
      case Page::Cards:
        title="Flashcards";
        if (cards.empty()) { add("No cards", "Import cards.tsv"); add("Reload files"); }
        else { add(std::to_string(card+1)+" / "+std::to_string(cards.size()), std::to_string(known)+" known"); add(field(cards[card],0)); if (revealed) { add(field(cards[card],1)); add("Known"); add("Again"); } else add("Reveal answer"); add("Next card"); }
        break;
      case Page::Focus:
        title="Focus"; add(clockText(), isBreak?"Break":"Study"); add(running?"Pause":"Start"); add("Reset"); add("Study duration",std::to_string(workMinutes)+" min"); add("Break duration",std::to_string(breakMinutes)+" min"); add("Completed sessions",std::to_string(sessions)); break;
      case Page::News:
        title="News"; add("Reload offline digest"); for (const auto& n:news) add(field(n,0)); break;
      case Page::Article:
        title="Article"; if(article<int(news.size())) { add(field(news[article],0)); auto s=field(news[article],1); for(size_t p=0;p<s.size();) { auto end=std::min(p+110,s.size()); if(end<s.size()){auto cut=s.rfind(' ',end); if(cut!=std::string::npos&&cut>p) end=cut; while(end>p&&(static_cast<unsigned char>(s[end])&0xc0)==0x80)--end;} if(end==p)break; add(s.substr(p,end-p)); p=end; while(p<s.size()&&s[p]==' ')++p; } } break;
      case Page::Days:
        title="Timetable"; for(int i=0;i<6;++i) add(std::string(1,char('A'+i))+" Day"); break;
      case Page::Day:
        title=std::string(1,char('A'+day))+" Day";
        for(const auto& l:lessons) if(field(l,0)==std::string(1,char('A'+day))) add(field(l,2),field(l,1)+"  "+field(l,3));
        if(rows.empty()) add("No lessons", "Import timetable.tsv"); break;
    }
    if(!notice.empty()) add(notice);
    items.clear(); items.resize(rows.size());
    for(size_t i=0;i<rows.size();++i){items[i].label=rows[i].label.c_str();items[i].value=rows[i].value.empty()?nullptr:rows[i].value.c_str();items[i].actionValue=static_cast<int16_t>(i);}
    requestUpdate();
  }
  void show(Page p) { page=p; notice.clear(); nav.reset(); app.clearTapFlash(); refresh(); }
  void reload() { tasks=load("tasks.tsv"); cards=load("cards.tsv"); news=load("news.tsv"); lessons=load("timetable.tsv"); card=0; revealed=false; }
  void editTask(bool creating) {
    const int index=selectedTask;
    auto keyboard=makeUniqueNoThrow<KeyboardEntryActivity>(renderer,mappedInput,creating?"New task":"Edit task",creating?"":field(tasks[index],1),96);
    if(!keyboard)return;
    startActivityForResult(std::move(keyboard),[this,creating,index](const ActivityResult& result){
      auto* value=std::get_if<KeyboardResult>(&result.data); if(result.isCancelled||!value||value->text.empty())return;
      auto next=tasks;
      if(creating){if(next.size()>=120){notice="Task limit reached";refresh();return;}next.push_back("0\t"+clean(value->text));}
      else if(index>=0&&index<int(next.size()))next[index]=field(next[index],0)+"\t"+clean(value->text);
      if(save("tasks.tsv",next)){tasks=std::move(next);notice.clear();}else notice="Save failed";
      refresh();
    });
  }
  int listCount() const override { return int(items.size()); }
  const char* headerTitle() const override { return title.c_str(); }
  void buildScreen(UiScreen& screen) override {
    namespace fui=freeink::ui;
    const auto& m=UITheme::getInstance().getMetrics();
    screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(m.topPadding+m.headerHeight),0,static_cast<int16_t>(m.buttonHintsHeight),0});
    screen.spacer(static_cast<int16_t>(m.verticalSpacing));
    fui::ListProps props; props.items=items.data(); props.count=items.size(); props.action=ACTION_ROW; props.inputMask=fui::InputTouch; props.labelText=screen.theme().smallText; props.labelText.maxLines=3; props.valueInset=8;
    syncListViewport(screen,props); screen.list(props);
  }
  void activateIndex(int i) override {
    app.clearTapFlash();
    if(i<0||i>=listCount())return;
    switch(page){
      case Page::Home: if(i<5){const Page pages[]={Page::Tasks,Page::Cards,Page::Focus,Page::News,Page::Days};show(pages[i]);}else if(i==5)activityManager.goToSettings();return;
      case Page::Tasks: if(i==0)editTask(true);else if(i<=int(tasks.size())){selectedTask=i-1;show(Page::Task);}return;
      case Page::Task: if(i==1||i==3){auto next=tasks;if(i==1)next[selectedTask]=(field(next[selectedTask],0)=="1"?"0\t":"1\t")+field(next[selectedTask],1);else next.erase(next.begin()+selectedTask);if(save("tasks.tsv",next)){tasks=std::move(next);show(Page::Tasks);}else{notice="Save failed";refresh();}}else if(i==2)editTask(false);return;
      case Page::Cards: if(cards.empty()){if(i==1){reload();refresh();}return;} if(!revealed&&i==2)revealed=true;else if((revealed&&i>=3&&i<=5)||(!revealed&&i==3)){if(revealed&&i==3)++known;if(revealed&&i==4)++missed;card=(card+1)%cards.size();revealed=false;}refresh();return;
      case Page::Focus: if(i==1){if(running){remaining=left();running=false;}else{started=millis();running=true;}}else if(i==2){running=false;isBreak=false;remaining=workMinutes*60000UL;}else if(!running&&(i==3||i==4)){auto& v=i==3?workMinutes:breakMinutes;v=v>=60?5:v+5;remaining=(isBreak?breakMinutes:workMinutes)*60000UL;}refresh();return;
      case Page::News: if(i==0){news=load("news.tsv");refresh();}else if(i<=int(news.size())){article=i-1;show(Page::Article);}return;
      case Page::Days: if(i<6){day=i;show(Page::Day);}return;
      default:return;
    }
  }
  void onBackButton() override {
    switch(page){case Page::Home:finish();return;case Page::Task:show(Page::Tasks);return;case Page::Day:show(Page::Days);return;case Page::Article:show(Page::News);return;default:show(Page::Home);return;}
  }
 public:
  PiccoProductivity(GfxRenderer& r,MappedInputManager& m):UiListActivity("PiccoProductivity",r,m){}
  void onEnter() override {reload(); UiListActivity::onEnter();refresh();}
  bool preventAutoSleep() override {return running;}
  void loop() override {
    if(running){auto l=left();if(!l){running=false;if(!isBreak)++sessions;isBreak=!isBreak;remaining=(isBreak?breakMinutes:workMinutes)*60000UL;if(page==Page::Focus)refresh();}else if(page==Page::Focus&&uint32_t(millis()-lastShown)>=15000){lastShown=millis();refresh();}}
    UiListActivity::loop();
  }
};
