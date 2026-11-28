#pragma once

#include <Arduino.h>
#include <HalStorage.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "activities/UiListActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

// Picco productivity tools. Reader and plugin files are not modified.
class PiccoProductivity final : public UiListActivity {
  using Lines = std::vector<std::string>;
  enum class Page { Home, Tasks, Task, Deck, Review, Card, Days, Day, Lesson, Focus, News, Article };
  struct Row {
    std::string label, value;
  };
  Page page = Page::Home;
  Page entryPage = Page::Home;
  std::vector<Row> rows;
  std::vector<freeink::ui::ListItem> items;
  Lines tasks, cards, lessons, news;
  std::vector<size_t> dayRows;
  std::string title = "Productivity", notice, draftQuestion, draftAnswer, draftPeriod, draftSubject, draftRoom;
  size_t selectedTask = 0, selectedCard = 0, selectedLesson = 0, article = 0, card = 0;
  int day = 0;
  bool newCard = false, newLesson = false, revealed = false, running = false, isBreak = false;
  unsigned known = 0, missed = 0, sessions = 0, studyMinutes = 0;
  unsigned workMinutes = 25, breakMinutes = 5;
  uint32_t remaining = 25 * 60000UL, started = 0, lastShown = 0;
  static constexpr const char* root = "/picco-productivity";
  static constexpr size_t limit = 120;

  static std::string path(const char* file) { return std::string(root) + "/" + file; }
  static std::string clean(std::string s) {
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    return s;
  }
  static Lines load(const char* file) {
    std::string data;
    Lines result;
    if (!Storage.readFileToString("PICCO", path(file), 32768, data)) return result;
    size_t pos = 0;
    while (pos < data.size() && result.size() < limit) {
      auto end = data.find('\n', pos);
      if (end == std::string::npos) end = data.size();
      auto line = data.substr(pos, end - pos);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty() && line.size() <= 1024) result.push_back(std::move(line));
      pos = end + 1;
    }
    return result;
  }
  static bool save(const char* file, const Lines& data) {
    const auto dst = path(file);
    const auto tmp = dst + ".tmp";
    if (!Storage.ensureDirectoryExists(root)) return false;
    HalFile f;
    if (!Storage.openFileForWrite("PICCO", tmp, f)) return false;
    bool ok = !std::any_of(data.begin(), data.end(), [&f](const std::string& line) {
      return f.write(line.data(), line.size()) != line.size() || f.write(uint8_t('\n')) != 1;
    });
    ok = f.close() && ok;
    if (ok) ok = Storage.replaceFile(tmp.c_str(), dst.c_str());
    if (!ok) Storage.remove(tmp.c_str());
    return ok;
  }
  static std::string field(const std::string& s, unsigned index) {
    size_t start = 0;
    while (index--) {
      auto pos = s.find('\t', start);
      if (pos == std::string::npos) return {};
      start = pos + 1;
    }
    auto end = s.find('\t', start);
    return s.substr(start, end == std::string::npos ? end : end - start);
  }
  static unsigned number(const std::string& s, unsigned fallback, unsigned maximum) {
    if (s.empty() || s.size() > 9) return fallback;
    unsigned n = 0;
    for (char c : s) {
      if (c < '0' || c > '9') return fallback;
      n = n * 10 + unsigned(c - '0');
      if (n > maximum) return fallback;
    }
    return n;
  }
  void add(std::string label, std::string value = {}) { rows.push_back({std::move(label), std::move(value)}); }
  std::string dayName() const { return std::string(1, char('A' + day)); }
  uint32_t left() const {
    if (!running) return remaining;
    auto elapsed = uint32_t(millis() - started);
    return elapsed >= remaining ? 0 : remaining - elapsed;
  }
  std::string clockText() const {
    char buf[24];
    auto sec = (left() + 999) / 1000;
    snprintf(buf, sizeof(buf), "%02lu:%02lu", static_cast<unsigned long>(sec / 60),
             static_cast<unsigned long>(sec % 60));
    return buf;
  }
  void appendArticle(const std::string& text) {
    for (size_t p = 0; p < text.size();) {
      auto end = std::min(p + 96, text.size());
      if (end < text.size()) {
        auto cut = text.rfind(' ', end);
        if (cut != std::string::npos && cut > p) end = cut;
        while (end > p && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
      }
      if (end == p) break;
      add(text.substr(p, end - p));
      p = end;
      while (p < text.size() && text[p] == ' ') ++p;
    }
  }
  void refresh() {
    // Discard old borrowed label pointers before changing the strings.
    items.clear();
    rows.clear();
    switch (page) {
      case Page::Home:
        title = "School tools";
        add("Timetable", "A-F days");
        add("Tasks", std::to_string(std::count_if(tasks.begin(), tasks.end(), [](const std::string& t) {
              return field(t, 0) != "1";
            })) + " open");
        add("Flashcards", std::to_string(cards.size()) + " cards");
        add("Focus timer", running ? clockText() : "Study");
        add("Offline news", std::to_string(news.size()) + " articles");
        add("Device settings");
        break;
      case Page::Tasks:
        title = "Tasks";
        add("New task");
        for (const auto& t : tasks) add(field(t, 1), field(t, 0) == "1" ? "Done" : "Open");
        break;
      case Page::Task:
        if (selectedTask >= tasks.size()) { page = Page::Tasks; refresh(); return; }
        title = "Task";
        add(field(tasks[selectedTask], 1));
        add(field(tasks[selectedTask], 0) == "1" ? "Mark incomplete" : "Complete");
        add("Edit title");
        add("Delete task");
        break;
      case Page::Deck:
        title = "Flashcards";
        add("Study cards", std::to_string(cards.size()));
        add("New flashcard");
        for (const auto& c : cards) add(field(c, 0));
        break;
      case Page::Review:
        title = "Review";
        if (cards.empty()) { add("No flashcards"); break; }
        add(std::to_string(card + 1) + " / " + std::to_string(cards.size()), std::to_string(known) + " correct");
        add(field(cards[card], 0));
        if (revealed) {
          add(field(cards[card], 1));
          add("Correct");
          add("Again");
        } else {
          add("Reveal answer");
          add("Skip");
        }
        break;
      case Page::Card:
        title = newCard ? "New flashcard" : "Edit flashcard";
        add("Question", draftQuestion.empty() ? "Set" : draftQuestion);
        add("Answer", draftAnswer.empty() ? "Set" : draftAnswer);
        add("Save flashcard");
        if (!newCard) add("Delete flashcard");
        break;
      case Page::Days:
        title = "Timetable";
        for (int i = 0; i < 6; ++i) add(std::string(1, char('A' + i)) + " Day");
        break;
      case Page::Day:
        title = dayName() + " Day";
        add("Add lesson");
        dayRows.clear();
        for (size_t i = 0; i < lessons.size(); ++i) {
          if (field(lessons[i], 0) != dayName()) continue;
          dayRows.push_back(i);
          add(field(lessons[i], 2), field(lessons[i], 1) + "  " + field(lessons[i], 3));
        }
        break;
      case Page::Lesson:
        title = dayName() + " Day / Lesson";
        add("Period or time", draftPeriod.empty() ? "Set" : draftPeriod);
        add("Subject", draftSubject.empty() ? "Set" : draftSubject);
        add("Room", draftRoom.empty() ? "Optional" : draftRoom);
        add("Save lesson");
        if (!newLesson) add("Delete lesson");
        break;
      case Page::Focus:
        title = "Focus timer";
        add(clockText(), isBreak ? "Break" : "Study");
        add(running ? "Pause" : "Start");
        add("Reset");
        add("Study duration", std::to_string(workMinutes) + " min");
        add("Break duration", std::to_string(breakMinutes) + " min");
        add("Completed sessions", std::to_string(sessions));
        add("Total completed study", std::to_string(studyMinutes) + " min");
        break;
      case Page::News:
        title = "Offline news";
        add("Reload offline digest");
        for (const auto& n : news) add(field(n, 0));
        if (news.empty()) add("Import news.tsv via Mac");
        break;
      case Page::Article:
        title = "Article";
        if (article < news.size()) { add(field(news[article], 0)); appendArticle(field(news[article], 1)); }
        break;
    }
    if (!notice.empty()) add(notice);
    items.resize(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
      items[i].label = rows[i].label.c_str();
      items[i].value = rows[i].value.empty() ? nullptr : rows[i].value.c_str();
      items[i].actionValue = static_cast<int16_t>(i);
    }
    requestUpdate();
  }
  void show(Page p) {
    page = p;
    notice.clear();
    nav.reset();
    app.clearTapFlash();
    refresh();
  }
  void fail(const char* message) { notice = message; refresh(); }
  bool persist(const char* file, Lines& current, Lines next) {
    if (!save(file, next)) { fail("Save failed"); return false; }
    current = std::move(next);
    notice.clear();
    return true;
  }
  void saveFocus() {
    if (!save("focus.tsv", {std::to_string(workMinutes) + "\t" + std::to_string(breakMinutes) + "\t" +
                              std::to_string(sessions) + "\t" + std::to_string(studyMinutes)})) {
      notice = "Could not save timer totals";
    }
  }
  void reload() {
    tasks = load("tasks.tsv"); cards = load("cards.tsv"); lessons = load("timetable.tsv"); news = load("news.tsv");
    card = 0; revealed = false;
    auto stats = load("focus.tsv");
    if (!stats.empty()) {
      workMinutes = std::max(5U, number(field(stats[0], 0), 25, 60));
      breakMinutes = std::max(5U, number(field(stats[0], 1), 5, 60));
      sessions = number(field(stats[0], 2), 0, 999999999);
      studyMinutes = number(field(stats[0], 3), 0, 999999999);
    }
    if (!running) remaining = (isBreak ? breakMinutes : workMinutes) * 60000UL;
  }
  void editText(const char* prompt, const std::string& initial, int maxLength,
                std::function<void(std::string)> callback) {
    auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, prompt, initial, maxLength);
    if (!keyboard) { fail("Keyboard unavailable"); return; }
    startActivityForResult(std::move(keyboard), [callback = std::move(callback)](const ActivityResult& result) {
      auto* value = std::get_if<KeyboardResult>(&result.data);
      if (!result.isCancelled && value) callback(clean(value->text));
    });
  }
  void editTask(bool creating) {
    if (creating && tasks.size() >= limit) { fail("Task limit reached"); return; }
    const auto index = selectedTask;
    editText(creating ? "New task" : "Edit task", creating ? "" : field(tasks[index], 1), 96,
             [this, creating, index](std::string text) {
               if (text.empty()) return;
               auto next = tasks;
               if (creating) next.push_back("0\t" + text);
               else if (index < next.size()) next[index] = field(next[index], 0) + "\t" + text;
               if (persist("tasks.tsv", tasks, std::move(next))) refresh();
             });
  }
  void openCard(bool creating, size_t index = 0) {
    if (creating && cards.size() >= limit) { fail("Flashcard limit reached"); return; }
    newCard = creating; selectedCard = index;
    draftQuestion = creating ? "" : field(cards[index], 0);
    draftAnswer = creating ? "" : field(cards[index], 1);
    show(Page::Card);
  }
  void openLesson(bool creating, size_t index = 0) {
    if (creating && lessons.size() >= limit) { fail("Lesson limit reached"); return; }
    newLesson = creating; selectedLesson = index;
    draftPeriod = creating ? "" : field(lessons[index], 1);
    draftSubject = creating ? "" : field(lessons[index], 2);
    draftRoom = creating ? "" : field(lessons[index], 3);
    show(Page::Lesson);
  }
  int listCount() const override { return static_cast<int>(items.size()); }
  const char* headerTitle() const override { return title.c_str(); }
  void buildScreen(UiScreen& screen) override {
    namespace fui = freeink::ui;
    const auto& m = UITheme::getInstance().getMetrics();
    screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(m.topPadding + m.headerHeight), 0,
                                                static_cast<int16_t>(m.buttonHintsHeight), 0});
    screen.spacer(static_cast<int16_t>(m.verticalSpacing));
    fui::ListProps props;
    props.items = items.data(); props.count = items.size(); props.action = ACTION_ROW;
    props.inputMask = fui::InputTouch; props.labelText = screen.theme().smallText;
    props.labelText.maxLines = 3; props.valueInset = 8;
    syncListViewport(screen, props);
    screen.list(props);
  }
  void activateIndex(int i) override {
    app.clearTapFlash();
    if (i < 0 || i >= listCount()) return;
    auto index = static_cast<size_t>(i);
    switch (page) {
      case Page::Home: {
        const Page pages[] = {Page::Days, Page::Tasks, Page::Deck, Page::Focus, Page::News};
        if (i < 5) show(pages[i]);
        else if (i == 5) { running = false; activityManager.goToSettings(); }
        return;
      }
      case Page::Tasks:
        if (i == 0) editTask(true);
        else if (index <= tasks.size()) { selectedTask = index - 1; show(Page::Task); }
        return;
      case Page::Task: {
        if (selectedTask >= tasks.size()) return;
        if (i == 2) { editTask(false); return; }
        if (i != 1 && i != 3) return;
        auto next = tasks;
        if (i == 1) next[selectedTask] = (field(next[selectedTask], 0) == "1" ? "0\t" : "1\t") + field(next[selectedTask], 1);
        else next.erase(next.begin() + selectedTask);
        if (persist("tasks.tsv", tasks, std::move(next))) show(Page::Tasks);
        return;
      }
      case Page::Deck:
        if (i == 0 && !cards.empty()) { card = 0; known = missed = 0; revealed = false; show(Page::Review); }
        else if (i == 1) openCard(true);
        else if (i >= 2 && index - 2 < cards.size()) openCard(false, index - 2);
        return;
      case Page::Review:
        if (cards.empty()) return;
        if (!revealed && i == 2) revealed = true;
        else if ((!revealed && i == 3) || (revealed && (i == 3 || i == 4))) {
          if (revealed) { if (i == 3) ++known; else ++missed; }
          card = (card + 1) % cards.size(); revealed = false;
        } else return;
        refresh(); return;
      case Page::Card: {
        if (i == 0) editText("Question", draftQuestion, 96, [this](std::string s) { draftQuestion = std::move(s); refresh(); });
        else if (i == 1) editText("Answer", draftAnswer, 96, [this](std::string s) { draftAnswer = std::move(s); refresh(); });
        else if (i == 2 || (i == 3 && !newCard)) {
          auto next = cards;
          if (i == 2) {
            if (draftQuestion.empty() || draftAnswer.empty()) { fail("Set question and answer first"); return; }
            auto line = draftQuestion + "\t" + draftAnswer;
            if (newCard) next.push_back(std::move(line)); else next[selectedCard] = std::move(line);
          } else next.erase(next.begin() + selectedCard);
          if (persist("cards.tsv", cards, std::move(next))) show(Page::Deck);
        }
        return;
      }
      case Page::Days:
        if (i < 6) { day = i; show(Page::Day); }
        return;
      case Page::Day:
        if (i == 0) openLesson(true);
        else if (index <= dayRows.size()) openLesson(false, dayRows[index - 1]);
        return;
      case Page::Lesson: {
        if (i == 0) editText("Period or time", draftPeriod, 32, [this](std::string s) { draftPeriod = std::move(s); refresh(); });
        else if (i == 1) editText("Subject", draftSubject, 64, [this](std::string s) { draftSubject = std::move(s); refresh(); });
        else if (i == 2) editText("Room", draftRoom, 32, [this](std::string s) { draftRoom = std::move(s); refresh(); });
        else if (i == 3 || (i == 4 && !newLesson)) {
          auto next = lessons;
          if (i == 3) {
            if (draftSubject.empty() || draftPeriod.empty()) { fail("Set period and subject first"); return; }
            auto line = dayName() + "\t" + draftPeriod + "\t" + draftSubject + "\t" + draftRoom;
            if (newLesson) next.push_back(std::move(line)); else next[selectedLesson] = std::move(line);
          } else next.erase(next.begin() + selectedLesson);
          if (persist("timetable.tsv", lessons, std::move(next))) show(Page::Day);
        }
        return;
      }
      case Page::Focus:
        if (i == 1) {
          if (running) { remaining = left(); running = false; }
          else { started = millis(); lastShown = started; running = true; }
        } else if (i == 2) { running = false; isBreak = false; remaining = workMinutes * 60000UL; }
        else if (!running && (i == 3 || i == 4)) {
          auto& v = i == 3 ? workMinutes : breakMinutes;
          v = v >= 60 ? 5 : v + 5;
          remaining = (isBreak ? breakMinutes : workMinutes) * 60000UL;
          saveFocus();
        }
        refresh(); return;
      case Page::News:
        if (i == 0) { news = load("news.tsv"); refresh(); }
        else if (index <= news.size()) { article = index - 1; show(Page::Article); }
        return;
      default: return;
    }
  }
  void onBackButton() override {
    switch (page) {
      case Page::Home: running = false; finish(); return;
      case Page::Task: show(Page::Tasks); return;
      case Page::Card: case Page::Review: show(Page::Deck); return;
      case Page::Lesson: show(Page::Day); return;
      case Page::Day: show(Page::Days); return;
      case Page::Article: show(Page::News); return;
      default: if (page == entryPage) { running = false; finish(); } else show(Page::Home); return;
    }
  }

 public:
  PiccoProductivity(GfxRenderer& r, MappedInputManager& m, int initial = -1)
      : UiListActivity("PiccoProductivity", r, m) {
    const Page pages[] = {Page::Days, Page::Tasks, Page::Deck, Page::Focus, Page::News};
    if (initial >= 0 && initial < 5) entryPage = page = pages[initial];
  }
  void onEnter() override { reload(); UiListActivity::onEnter(); refresh(); }
  bool preventAutoSleep() override { return running; }
  void loop() override {
    if (running) {
      auto l = left();
      if (!l) {
        running = false;
        if (!isBreak) { ++sessions; studyMinutes += workMinutes; }
        isBreak = !isBreak;
        remaining = (isBreak ? breakMinutes : workMinutes) * 60000UL;
        saveFocus();
        if (page == Page::Focus || page == Page::Home) refresh();
      } else if (page == Page::Focus && uint32_t(millis() - lastShown) >= 15000) {
        lastShown = millis(); refresh();
      }
    }
    UiListActivity::loop();
  }
};
