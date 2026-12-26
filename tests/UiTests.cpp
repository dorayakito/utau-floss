// SPDX-License-Identifier: GPL-3.0-or-later
// Window tests, without a screen (QT_QPA_PLATFORM=offscreen): the phonemizer builder, the theme
// preview, the playhead camera, the flow layout and the screen reader names. They use only what the
// widgets show (object names, signals, public calls), so they keep working when the code inside changes.
#include "core/lyrics/PhonemizerDraft.hpp"
#include "ui/dialogs/ReportDialog.hpp"
#include "ui/dialogs/SettingsDialog.hpp"
#include "ui/app/AccessibleNames.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/DiscordPresence.hpp"
#include "ui/app/MidiKeyboard.hpp"
#include "ui/app/Portraits.hpp"
#include "ui/dialogs/PortraitMapDialog.hpp"
#include "ui/app/Recovery.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/dialogs/ColorThemeEditor.hpp"
#include "ui/dialogs/PhonemizerBuilder.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/showcase/ShowcaseDialog.hpp"
#include "ui/showcase/ShowcaseFile.hpp"
#include "ui/showcase/ShowcaseHistory.hpp"
#include "audio/playback/AudioPlayer.hpp"
#include "core/formats/UstWriter.hpp"
#include "core/system/AtomicFile.hpp"
#include "ui/widgets/FlowLayout.hpp"

#include <QUrlQuery>
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProxyStyle>
#include <QPushButton>
#include <QMouseEvent>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QFile>
#include <QRegularExpression>
#include <QHash>
#include <QDirIterator>
#include <QTabWidget>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <utility>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <set>
#include <iostream>
#include <string>
#include <vector>

#if UTAU_HAS_MIDI
#include <RtMidi.h>
#endif

using namespace utau;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "UI test failed: " << what << '\n';
    ++failures;
}

void wait(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
}

bool waitFor(const std::function<bool()>& done, int ms = 2000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms) return false;
        QApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
    return true;
}

/// Answers the next message box with Yes as soon as it opens.
void answerNextQuestion() {
    auto* timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [timer]() {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (auto* box = qobject_cast<QMessageBox*>(w); box && box->isVisible()) {
                if (QAbstractButton* yes = box->button(QMessageBox::Yes)) yes->click();
                else box->accept();
                timer->deleteLater();
                return;
            }
        }
    });
    timer->start(10);
}

template <typename W>
W* child(QWidget* parent, const char* name) {
    W* w = parent->findChild<W*>(QString::fromLatin1(name));
    check(w != nullptr, std::string("widget not found: ") + name);
    return w;
}

// ---- Phonemizer builder ------------------------------------------------------------------------

std::string cvFile(const std::string& name) {
    core::PhonemizerDraft d;
    d.name = name;
    d.vowels = {"a", "i", "u"};
    d.consonants = {"k", "s"};
    const auto method = core::phonemizerMethod("CV");
    for (const auto& f : method.note) d.note.push_back({f, {}});
    for (const auto& f : method.end) d.end.push_back({f, {}});
    return core::writePhonemizerDraft(d);
}

void phonemizerBuilder() {
    QString savedName, savedText;
    ui::PhonemizerBuilder::Context ctx;
    ctx.aliases = {"- ka", "a ka", "a k", "ka", "sa", "a sa", "a s", "i", "- i", "a -", "chi", "ch", "u R", "ka2"};
    ctx.exists = [&ctx](const std::string& a) { return std::find(ctx.aliases.begin(), ctx.aliases.end(), a) != ctx.aliases.end(); };
    ctx.save = [&](const QString& name, const QString& text) {
        savedName = name;
        savedText = text;
        return QString();
    };

    ui::PhonemizerBuilder builder(QString::fromStdString(cvFile("")), ctx);
    builder.resize(900, 700);
    builder.show();
    auto* ok = child<QPushButton>(&builder, "ok");
    auto* status = child<QLabel>(&builder, "status");
    auto* name = child<QLineEdit>(&builder, "name");
    auto* tabs = child<QTabWidget>(&builder, "tabs");
    if (!ok || !status || !name || !tabs) return;

    // No name: not ready to save.
    wait(250);
    check(!ok->isEnabled(), "builder: OK is enabled without a name");
    name->setText("Test CV");
    check(waitFor([ok]() { return ok->isEnabled(); }), "builder: OK stays off once the file is named; status: " +
                                                             status->text().toStdString());

    // Read from the voicebank: the sounds its aliases use become chips.
    const int chipsBefore = static_cast<int>(builder.findChildren<QPushButton*>("chip").size());
    if (auto* read = child<QPushButton>(&builder, "readVoicebank")) read->click();
    wait(50);
    const int chipsAfter = static_cast<int>(builder.findChildren<QPushButton*>("chip").size());
    check(chipsAfter == chipsBefore + 1, "builder: reading the voicebank adds ch (chips " + std::to_string(chipsBefore) +
                                             " -> " + std::to_string(chipsAfter) + ")");

    // A ready-made method replaces the formulas, after asking.
    QAbstractButton* vcv = nullptr;
    for (auto* b : builder.findChildren<QAbstractButton*>()) {
        if (b->property("method").toString() == "VCV") vcv = b;
    }
    check(vcv != nullptr, "builder: no VCV method card");
    if (vcv) {
        vcv->click();
        answerNextQuestion();
        if (auto* use = child<QPushButton>(&builder, "useMethod")) use->click();
        wait(50);
    }
    auto* text = child<QPlainTextEdit>(&builder, "text");
    if (!text) return;
    tabs->setCurrentIndex(tabs->count() - 1);
    check(text->toPlainText().contains("{pv} {cv}"), "builder: the VCV formulas are not in the file");

    // The test tab sings the lyrics with the bank: one row per note.
    auto* lyrics = child<QLineEdit>(&builder, "testLyrics");
    auto* table = child<QTableWidget>(&builder, "testTable");
    if (lyrics && table) {
        lyrics->setText("ka sa i");
        tabs->setCurrentIndex(tabs->count() - 2);
        check(table->rowCount() == 3, "builder: the test has " + std::to_string(table->rowCount()) + " rows for 3 notes");
        // Columns: lyric, sounds, before the beat, on the beat, after the vowel.
        const QTableWidgetItem* onBeat = table->item(1, 3);
        check(onBeat && onBeat->text() == "a sa",
              "builder: the second note does not sing \"a sa\" (" + (onBeat ? onBeat->text().toStdString() : std::string("none")) + ")");
        // "a i" is not in the bank: the next formula of the method, plain "i", sings instead.
        const QTableWidgetItem* fallback = table->item(2, 3);
        check(fallback && fallback->text() == "i",
              "builder: a missing alias does not fall back to \"i\" (" + (fallback ? fallback->text().toStdString() : std::string("none")) + ")");
    }

    // Text written by hand: a broken formula turns OK off, fixing it back on.
    tabs->setCurrentIndex(tabs->count() - 1);
    const QString good = text->toPlainText();
    text->setPlainText(good + "\n[note]\n{cv\n");
    check(waitFor([ok]() { return !ok->isEnabled(); }), "builder: a broken formula keeps OK on");
    text->setPlainText(good);
    check(waitFor([ok]() { return ok->isEnabled(); }), "builder: fixing the text does not turn OK back on");

    ok->click();
    check(savedName == "Test CV", "builder: saved as \"" + savedName.toStdString() + "\"");
    check(savedText.contains("{pv} {cv}"), "builder: the saved file has not the VCV formulas");
}

// ---- Theme preview -------------------------------------------------------------------------------

void themePreview() {
    ui::ColorThemeEditor editor{QString()};
    editor.show();
    auto* combo = editor.findChild<QComboBox*>();
    check(combo != nullptr, "theme: no list");
    if (!combo) return;
    QStringList previews;
    QObject::connect(&editor, &ui::ColorThemeEditor::previewRequested, &editor,
                     [&previews](const core::ColorTheme& theme, bool) { previews << QString::fromStdString(theme.name); });
    wait(100);
    previews.clear();

    // Hovering items in a quick sweep previews only where the mouse stops.
    int a = -1, b = -1;
    for (int i = 0; i < combo->count(); ++i) {
        if (!(combo->model()->flags(combo->model()->index(i, 0)) & Qt::ItemIsSelectable)) continue; // a heading
        if (i == combo->currentIndex()) continue;
        if (a < 0) a = i;
        else if (b < 0) b = i;
    }
    check(a >= 0 && b >= 0, "theme: fewer than three themes");
    if (a < 0 || b < 0) return;
    emit combo->highlighted(a);
    emit combo->highlighted(b);
    check(waitFor([&previews]() { return !previews.isEmpty(); }, 500), "theme: hovering shows no preview");
    wait(100);
    check(previews.size() == 1, "theme: a sweep over two themes previewed " + std::to_string(previews.size()) + " times");
    const QString hovered = combo->itemData(b).toString().isEmpty() ? combo->itemText(b) : combo->itemData(b).toString();
    check(!previews.isEmpty() && (previews.last() == hovered || combo->itemText(b).contains(previews.last())),
          "theme: previewed \"" + (previews.isEmpty() ? std::string() : previews.last().toStdString()) + "\", hovered \"" +
              combo->itemText(b).toStdString() + "\"");
}

// ---- Playhead camera -----------------------------------------------------------------------------

void playheadCamera() {
    // Not shown: there is no OpenGL without a screen, and the camera needs only the size.
    ui::PianoRollWidget roll;
    roll.resize(1200, 500);
    roll.setFollowContinuous(true);
    roll.setFollowSmoothing(320);
    roll.setPlaybackActive(true);

    // Riding along: once past a third of the view, the playhead keeps its place on screen.
    double minLead = 1e9, maxLead = -1e9;
    int tick = 0;
    for (int frame = 0; frame < 240; ++frame) {
        tick += 20;
        roll.setPlayheadTick(tick);
        roll.followPlayhead();
        const auto view = roll.viewRange();
        const double lead = (tick - view.startTick) / std::max(1.0, view.endTick - view.startTick);
        if (frame >= 180) {
            minLead = std::min(minLead, lead);
            maxLead = std::max(maxLead, lead);
        }
        wait(4);
    }
    const auto view = roll.viewRange();
    const double ticksPerPx = (view.endTick - view.startTick) / std::max(1, roll.width());
    const double shakePx = (maxLead - minLead) * (view.endTick - view.startTick) / std::max(1e-9, ticksPerPx);
    check(shakePx <= 1.5, "camera: the playhead moves " + std::to_string(shakePx) + " px on screen while the view follows");
    check(minLead > 0.0 && maxLead < 1.0, "camera: the playhead left the view");

    // A jump glides there instead of cutting, and arrives.
    roll.setPlayheadTick(tick + 40000);
    roll.followPlayhead(true);
    const double right = roll.viewRange().startTick;
    check(tick + 40000 > roll.viewRange().endTick || right < tick + 40000 - 1,
          "camera: a jump is not a glide");
    check(waitFor([&roll, tick]() {
              roll.followPlayhead();
              const auto v = roll.viewRange();
              return tick + 40000 >= v.startTick && tick + 40000 <= v.endTick;
          }, 4000),
          "camera: after a jump the playhead never comes into view");
    roll.setPlaybackActive(false);
}

// ---- Vibrato lane --------------------------------------------------------------------------------

void vibratoStroke() {
    ui::PianoRollWidget roll;
    roll.resize(1200, 500);
    core::Note note;
    note.id = 1;
    note.startTick = 480;
    note.lengthTicks = 1920;
    note.lyric = "a";
    roll.setNotes({note});
    ui::PianoRollWidget::Lane lane;
    lane.tag = "vibrato";
    lane.mode = ui::PianoRollWidget::ParamMode::Vibrato;
    roll.setLanes({lane});
    const auto mouse = [&roll](QEvent::Type type, QPoint at) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent e(type, QPointF(at), QPointF(at), move ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&roll, &e);
    };
    const double start = roll.viewRange().startTick;
    const double perTick = 1200.0 / (roll.viewRange().endTick - start);
    const auto x = [&](int tick) { return static_cast<int>((tick - start) * perTick) + 40; };
    const int y = roll.height() - 40;
    mouse(QEvent::MouseButtonPress, {x(1500), y});
    mouse(QEvent::MouseMove, {x(1900), y});
    mouse(QEvent::MouseButtonRelease, {x(1900), y});
    const core::Note* drawn = roll.findNoteById(1);
    check(drawn && !drawn->vibratoCurve.empty(), "vibrato lane: a stroke made no curve");
    if (!drawn || drawn->vibratoCurve.empty()) return;
    const auto& curve = drawn->vibratoCurve;
    check(curve.front().value == 0.0 && curve.back().value == 0.0, "vibrato lane: the stroke spread over the whole note");
    int deep = 0, gaps = 0;
    bool inside = false;
    double first = 0.0, last = 0.0;
    for (const auto& p : curve) {
        check(p.value >= 0.0 && p.value <= 100.0, "vibrato lane: depth out of range");
        if (p.value > 0.0) {
            if (!deep++) first = p.offsetMs;
            last = p.offsetMs;
        }
    }
    for (const auto& p : curve) {
        inside = p.offsetMs >= first && p.offsetMs <= last;
        if (inside && p.value <= 0.0) ++gaps;
    }
    check(deep > 1 && gaps == 0, "vibrato lane: old points left inside the stroke");
}

// ---- Translations --------------------------------------------------------------------------------

/// Every text of the interface has its line in the Portuguese table (proper names included, as
/// themselves), with the same %1, %2... in both.
void translations() {
    const auto unescape = [](const QString& s) {
        QString out;
        for (int i = 0; i < s.size(); ++i) {
            if (s[i] == u'\\' && i + 1 < s.size()) {
                const QChar n = s[++i];
                out += n == u'n' ? QChar(u'\n') : n == u't' ? QChar(u'\t') : n;
            } else {
                out += s[i];
            }
        }
        return out;
    };
    const auto placeholders = [](const QString& s) {
        QStringList out;
        static const QRegularExpression number(QStringLiteral("%\\d"));
        for (auto it = number.globalMatch(s); it.hasNext();) out << it.next().captured();
        out.sort();
        return out;
    };
    QFile table(QStringLiteral(UTAU_SOURCE_DIR "/resources/i18n/pt_BR.tsv"));
    check(table.open(QIODevice::ReadOnly), "translations: cannot read the table");
    QHash<QString, QString> entries;
    for (const QString& line : QString::fromUtf8(table.readAll()).split(u'\n')) {
        const int tab = line.indexOf(u'\t');
        if (tab > 0 && !line.startsWith(u'#')) entries.insert(unescape(line.left(tab)), unescape(line.mid(tab + 1).trimmed()));
    }
    // T("..." "...") with one or more literals.
    static const QRegularExpression call(QStringLiteral(R"re(\bT\(\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)\))re"));
    static const QRegularExpression literal(QStringLiteral(R"re("((?:[^"\\\n]|\\.)*)")re"));
    QStringList wrong;
    int found = 0;
    QDirIterator files(QStringLiteral(UTAU_SOURCE_DIR "/src"), {"*.cpp", "*.hpp"}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile f(files.next());
        check(f.open(QIODevice::ReadOnly), "translations: cannot read a source");
        for (auto it = call.globalMatch(QString::fromUtf8(f.readAll())); it.hasNext();) {
            QString key;
            const QString literals = it.next().captured(1);
            for (auto part = literal.globalMatch(literals); part.hasNext();) key += unescape(part.next().captured(1));
            ++found;
            if (!entries.contains(key) || placeholders(entries.value(key)) != placeholders(key)) wrong << key;
        }
    }
    check(found > 500, "translations: the sources were not read");
    wrong.removeDuplicates();
    if (!wrong.isEmpty()) std::cerr << wrong.join(u'\n').toStdString() << '\n';
    check(wrong.isEmpty(), "translations: texts without a Portuguese line, or with other %n");
}

// ---- Settings ------------------------------------------------------------------------------------

/// The options that are also in the menus and the toolbar come back from the settings window as chosen.
void settingsDialog() {
    ui::AppSettings in;
    in.optimizeCrossfades = in.envelopeLink = in.showMinimap = in.showArrangement = false;
    in.showAliases = in.showWaves = in.showPortrait = in.followPlayhead = false;
    in.followContinuous = in.followVertical = false;
    in.metronome = in.countIn = true;
    in.followSmoothing = 3;
    ui::SettingsDialog dialog(in, false, false);
    dialog.showTab(QStringLiteral("Playback"));
    const ui::AppSettings out = dialog.settings();
    check(!out.optimizeCrossfades && !out.envelopeLink && !out.showMinimap && !out.showArrangement && !out.showAliases &&
              !out.showWaves && !out.showPortrait && !out.followPlayhead && !out.followContinuous && !out.followVertical &&
              out.metronome && out.countIn && out.followSmoothing == 3,
          "settings: an option of the menus was lost");
}

// ---- Loop ----------------------------------------------------------------------------------------

/// Shift-drag on the ruler marks the stretch to repeat; a plain click there only moves the playhead.
void loopMarking() {
    ui::PianoRollWidget roll;
    roll.resize(1200, 500);
    int from = -1, to = -1, marks = 0, moves = 0;
    QObject::connect(&roll, &ui::PianoRollWidget::loopMarked, [&](int a, int b) { from = a; to = b; ++marks; });
    QObject::connect(&roll, &ui::PianoRollWidget::playheadMoved, [&](int) { ++moves; });
    const auto drag = [&roll](int x1, int x2, Qt::KeyboardModifiers mods) {
        const auto send = [&](QEvent::Type type, int x) {
            const bool move = type == QEvent::MouseMove;
            QMouseEvent e(type, QPointF(x, 10), QPointF(x, 10), move ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
            QApplication::sendEvent(&roll, &e);
        };
        send(QEvent::MouseButtonPress, x1);
        send(QEvent::MouseMove, x2);
        send(QEvent::MouseButtonRelease, x2);
    };
    drag(600, 300, Qt::ShiftModifier); // from right to left as well
    check(marks == 1 && moves == 0 && from >= 0 && to > from, "loop: the ruler did not mark the stretch");
    drag(400, 400, Qt::ShiftModifier);
    check(marks == 1, "loop: a click without a drag is not a stretch");
    drag(400, 400, Qt::NoModifier);
    check(marks == 1 && moves == 1, "loop: a plain click moves the playhead");
    // A touch screen has no Shift: a drag marks, a tap still moves the playhead.
    roll.setRulerDragMarks(true);
    drag(300, 600, Qt::NoModifier);
    check(marks == 2 && moves == 1 && to > from, "loop: a finger drag did not mark the stretch");
    drag(400, 402, Qt::NoModifier);
    check(marks == 2 && moves == 2, "loop: a tap moves the playhead");
}

// ---- Resizing notes ------------------------------------------------------------------------------

/// What is drawn after the playhead does not get its red brush: the selection box was once filled with it.
void playheadBrush() {
    ui::PianoRollWidget roll;
    roll.resize(900, 500);
    QImage image(900, 500, QImage::Format_RGB32);
    QPainter p(&image);
    roll.setPlayheadTick(480);
    image.fill(Qt::white);
    roll.drawPlayhead(p, QRect(100, 40, 800, 400), QRect(100, 0, 800, 30));
    bool drawn = false;
    for (int x = 100; x < 900; ++x) drawn = drawn || image.pixelColor(x, 200) != QColor(Qt::white);
    check(drawn, "playhead: not drawn");
    check(p.brush().style() == Qt::NoBrush && !p.testRenderHint(QPainter::Antialiasing), "playhead: its brush stays on");
}

/// Reports carry what the person wrote and nothing that breaks the page or the address they go in.
void bugReports() {
    ui::BugReport report;
    report.what = QStringLiteral("<script>a</script> & 100% \u00e7#1");
    report.version = QStringLiteral("0.1.1-rc.4+30.gabc");
    report.system = QStringLiteral("Test");
    report.log = QString(200000, u'x') + QStringLiteral("END");
    QImage big(4000, 1000, QImage::Format_ARGB32);
    big.fill(Qt::transparent);
    report.pictures << big;
    const QJsonObject json = QJsonDocument::fromJson(ui::reportJson(report)).object();
    check(json.value("what").toString() == report.what && json.value("version").toString() == report.version, "report: text lost");
    check(json.value("log").toString().size() <= 60000 && json.value("log").toString().endsWith(QLatin1String("END")), "report: log not cut");
    const QImage sent = QImage::fromData(QByteArray::fromBase64(json.value("pictures").toArray().at(0).toString().toLatin1()));
    check(sent.width() == 1920 && sent.height() == 480 && sent.pixelColor(5, 5).lightness() > 250, "report: picture");
    check(!ui::reportHtml(report).contains(QLatin1String("<script>")), "report: text not escaped");
    const QUrlQuery query(ui::reportIssueUrl(report));
    check(query.queryItemValue("what", QUrl::FullyDecoded) == report.what, "report: address loses text");
    check(query.queryItemValue("version", QUrl::FullyDecoded).startsWith(report.version), "report: address loses the version");
    const QByteArray raw = ui::reportIssueUrl(report).toEncoded();
    check(raw.contains("rc.4%2B30"), "report: a bare + is read as a space");

    ui::ReportDialog without(QStringLiteral("log"), QUrl());
    check(!without.findChild<QPushButton*>("reportSend"), "report: Send with nowhere to send");
    ui::ReportDialog dialog(QStringLiteral("log"), QUrl(QStringLiteral("https://example.invalid/")));
    auto* send = dialog.findChild<QPushButton*>("reportSend");
    check(send && !send->isEnabled(), "report: an empty report can be sent");
    dialog.findChild<QPlainTextEdit*>("reportWhat")->setPlainText(QStringLiteral("It broke"));
    check(send && send->isEnabled(), "report: cannot be sent");
    for (int i = 0; i < 6; ++i) dialog.addPicture(big);
    check(dialog.report().pictures.size() == 4, "report: more pictures than the service takes");
    if (const QString shot = qEnvironmentVariable("UTAU_REPORT_SHOT"); !shot.isEmpty()) dialog.grab().save(shot);
}

/// Click a note and Shift+click a far one: all between them. Ctrl+click takes one out or puts it back.
void rangeSelection() {
    ui::PianoRollWidget roll;
    roll.resize(1200, 500);
    std::vector<core::Note> notes(5);
    for (int i = 0; i < 5; ++i) {
        notes[i].id = 10 - i; // the ids do not follow the time
        notes[i].startTick = 480 * i;
        notes[i].lengthTicks = 480;
        notes[i].noteNum = 60;
        notes[i].lyric = "a";
    }
    roll.setNotes(notes);
    const auto mouse = [&roll](QEvent::Type type, QPoint at, Qt::KeyboardModifiers mods) {
        QMouseEvent e(type, QPointF(at), QPointF(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, mods);
        QApplication::sendEvent(&roll, &e);
    };
    // The edges of the notes, from left to right: where the pointer turns into the resize arrows.
    std::vector<std::pair<int, int>> runs;
    int y = 0;
    for (; y < roll.height() && runs.size() != 6; y += 4) {
        runs.clear();
        for (int x = 0; x < roll.width(); ++x) {
            mouse(QEvent::MouseMove, {x, y}, Qt::NoModifier);
            if (roll.cursor().shape() != Qt::SizeHorCursor) continue;
            if (runs.empty() || x > runs.back().second + 1) runs.push_back({x, x});
            else runs.back().second = x;
        }
    }
    check(runs.size() == 6, "range: the five notes are not in the view");
    if (runs.size() != 6) return;
    y -= 4;
    const auto click = [&](int x, Qt::KeyboardModifiers mods) {
        mouse(QEvent::MouseButtonPress, {x, y}, mods);
        mouse(QEvent::MouseButtonRelease, {x, y}, mods);
    };
    const auto middle = [&runs](int i) { return (runs[i].second + runs[i + 1].first) / 2; };
    using Ids = std::set<int>;
    const auto is = [&roll](const Ids& ids) { return roll.selectedNoteIds() == ids; };
    click(middle(1), Qt::NoModifier);
    click(middle(3), Qt::ShiftModifier);
    check(is({9, 8, 7}), "range: the notes on the way are not selected");
    click(middle(2), Qt::ShiftModifier);
    check(is({9, 8}), "range: a nearer note does not shorten it");
    click(middle(0), Qt::ShiftModifier);
    check(is({10, 9}), "range: it does not go to the left of the first click");
    click(runs[5].first + 1, Qt::ShiftModifier); // the right edge of the last note, without a drag
    check(is({9, 8, 7, 6}), "range: a click on an edge does not count");
    check(roll.notes()[4].lengthTicks == 480, "range: a click on an edge changed the note");
    click(middle(2), Qt::ControlModifier);
    check(is({9, 7, 6}), "range: Ctrl+click does not take one out");
    click(middle(2), Qt::ControlModifier);
    check(is({9, 8, 7, 6}), "range: Ctrl+click does not put it back");
}

/// Ctrl+Y redoes on every system, in text boxes too.
void redoKey() {
    const auto keys = ui::redoShortcuts();
    check(keys.count(QKeySequence(Qt::CTRL | Qt::Key_Y)) == 1 && keys.count(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)) == 1,
          "redo: a key is missing or twice, which Qt takes as ambiguous");
    QLineEdit box;
    box.show();
    box.activateWindow();
    box.setFocus();
    check(waitFor([&box]() { return QApplication::focusWidget() == &box; }, 2000), "redo: the text box has no focus");
    box.insert("abc");
    box.undo();
    check(box.text().isEmpty(), "redo: nothing undone");
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Y, Qt::ControlModifier);
    QApplication::sendEvent(&box, &press);
    check(box.text() == "abc", "redo: Ctrl+Y does nothing in a text box");
}

void showcaseHistory() {
    ui::ShowcaseStyle a;
    ui::ShowcaseHistory h;
    h.reset(a);
    check(!h.canUndo(a) && !h.canRedo(a) && !h.undo(a), "history: a step out of nothing");
    ui::ShowcaseStyle b = a;
    b.blur = 77;
    check(h.canUndo(b), "history: a change just made cannot be undone");
    h.commit(b);
    ui::ShowcaseStyle c = b;
    c.layers.pop_back();
    check(h.undo(c) == b && h.undo(b) == a && !h.undo(a), "history: undo");
    check(h.redo(a) == b && h.redo(b) == c && !h.redo(c), "history: redo");
    h.undo(c);
    ui::ShowcaseStyle d = b;
    d.dim = 5;
    check(!h.canRedo(d) && !h.redo(d) && h.undo(d) == b, "history: a new change does not end the redo");
}

void detachedResize() {
    ui::PianoRollWidget roll;
    roll.resize(1200, 500);
    std::vector<core::Note> notes(2);
    for (int i = 0; i < 2; ++i) {
        notes[i].id = i + 1;
        notes[i].startTick = 480 + 960 * i;
        notes[i].lengthTicks = 960;
        notes[i].noteNum = 60;
        notes[i].lyric = "a";
    }

    const auto mouse = [&roll](QEvent::Type type, QPoint at, Qt::KeyboardModifiers mods) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent e(type, QPointF(at), QPointF(at), move ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
        QApplication::sendEvent(&roll, &e);
    };
    // Where the pointer turns into the resize arrows: the edges of the notes, from left to right.
    const auto edges = [&roll]() {
        for (int y = 0; y < roll.height(); y += 4) {
            std::vector<int> xs;
            for (int x = 0; x < roll.width(); ++x) {
                QMouseEvent hover(QEvent::MouseMove, QPointF(x, y), QPointF(x, y), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(&roll, &hover);
                if (roll.cursor().shape() == Qt::SizeHorCursor) xs.push_back(x);
            }
            if (!xs.empty()) return std::make_pair(xs, y);
        }
        return std::make_pair(std::vector<int>{}, 0);
    };

    roll.setNotes(notes);
    const auto [xs, y] = edges();
    check(!xs.empty(), "resize: no note edge under the pointer");
    if (xs.empty()) return;
    // The runs of x: left edge of the first note, the joint, right edge of the second.
    std::vector<std::pair<int, int>> runs;
    for (int x : xs) {
        if (runs.empty() || x > runs.back().second + 1) runs.push_back({x, x});
        else runs.back().second = x;
    }
    check(runs.size() == 3, "resize: expected two outer edges and the joint");
    if (runs.size() != 3) return;
    // Left of the joint is the end of the first note.
    const QPoint joint(runs[1].first + 1, y), back(joint.x() - 100, y), far(joint.x() + 100, y);
    const auto end = [&roll](int i) { return roll.notes()[i].startTick + roll.notes()[i].lengthTicks; };

    mouse(QEvent::MouseButtonPress, joint, Qt::NoModifier);
    mouse(QEvent::MouseMove, back, Qt::NoModifier);
    check(end(0) < 1440 && roll.notes()[1].startTick == end(0), "resize: touching notes move their joint together");
    // Shift pressed in the middle of the drag: the neighbour goes back to where it was.
    mouse(QEvent::MouseMove, back, Qt::ShiftModifier);
    check(end(0) < 1440 && roll.notes()[1].startTick == 1440 && end(1) == 2400, "resize: Shift leaves the neighbour alone");
    mouse(QEvent::MouseMove, far, Qt::ShiftModifier);
    check(end(0) == 1440 && roll.notes()[1].startTick == 1440, "resize: a detached note does not push into its neighbour");
    mouse(QEvent::MouseButtonRelease, far, Qt::ShiftModifier);

    // Shift from the press, on a note already selected: it resizes instead of leaving the selection.
    mouse(QEvent::MouseButtonPress, joint, Qt::ShiftModifier);
    mouse(QEvent::MouseMove, back, Qt::ShiftModifier);
    mouse(QEvent::MouseButtonRelease, back, Qt::ShiftModifier);
    check(end(0) < 1440 && roll.notes()[1].startTick == 1440, "resize: Shift on the edge of a selected note");
}

// ---- Flow layout ---------------------------------------------------------------------------------

/// As the macOS style does: a button's layout item is smaller than the button, which is drawn with
/// room around it for the focus ring. A layout that trusts the item stacks such buttons over each other.
class FocusRingStyle final : public QProxyStyle {
public:
    QRect subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const override {
        if (element == SE_PushButtonLayoutItem) return option->rect.adjusted(4, 6, -4, -6);
        return QProxyStyle::subElementRect(element, option, widget);
    }
};

void flowLayout() {
    FocusRingStyle style;
    QWidget host;
    auto* flow = new ui::FlowLayout(&host);
    QList<QPushButton*> buttons;
    for (int i = 0; i < 24; ++i) {
        auto* b = new QPushButton(QString("Button %1").arg(i * 37), &host);
        b->setStyle(&style);
        flow->addWidget(b);
        buttons << b;
    }
    host.resize(320, flow->heightForWidth(320));
    host.show();
    wait(50);
    for (int i = 0; i < buttons.size(); ++i) {
        const QRect gi = buttons[i]->geometry();
        check(gi.right() < host.width() + 1, "flow: a button runs past the right edge");
        check(gi.bottom() < host.height() + 1, "flow: a button is cut off at the bottom");
        check(gi.height() >= buttons[i]->sizeHint().height() && gi.width() >= buttons[i]->sizeHint().width(),
              "flow: button " + std::to_string(i) + " is smaller than it is drawn (" + std::to_string(gi.height()) + " px high)");
        for (int j = i + 1; j < buttons.size(); ++j) {
            check(!gi.intersects(buttons[j]->geometry()),
                  "flow: buttons " + std::to_string(i) + " and " + std::to_string(j) + " overlap");
        }
    }
}

// ---- Screen reader names -------------------------------------------------------------------------

void accessibleNames() {
    QWidget host;
    auto* mute = new QPushButton("M", &host);
    mute->setToolTip("Toggle Mute");
    auto* fx = new QPushButton("FX", &host);
    fx->setToolTip("Effects (2)...");
    auto* refresh = new QPushButton(QString::fromUtf8("\u21bb"), &host);
    refresh->setToolTip("<b>Reload</b> the list");
    auto* plain = new QPushButton("Export Audio", &host);
    plain->setToolTip("Writes a WAV file");
    auto* named = new QPushButton("S", &host);
    named->setAccessibleName("Solo");
    named->setToolTip("Toggle Solo");
    auto* slider = new QSlider(Qt::Horizontal, &host);
    slider->setToolTip("Volume of the layer\nDrag to change");
    host.show();
    wait(20);

    check(mute->accessibleName() == "Toggle Mute", "names: M is \"" + mute->accessibleName().toStdString() + "\"");
    check(fx->accessibleName() == "Effects (2)", "names: FX is \"" + fx->accessibleName().toStdString() + "\"");
    check(refresh->accessibleName() == "Reload the list", "names: the reload sign is \"" + refresh->accessibleName().toStdString() + "\"");
    check(plain->accessibleName().isEmpty(), "names: a button with words got a name of its own");
    check(named->accessibleName() == "Solo", "names: a name given in the code was replaced");
    check(slider->accessibleName() == "Volume of the layer", "names: the slider is \"" + slider->accessibleName().toStdString() + "\"");

    mute->setToolTip("Unmute");
    wait(10);
    check(mute->accessibleName() == "Unmute", "names: the name does not follow a new tooltip");
}

// ---- MIDI keyboard -------------------------------------------------------------------------------

void midiKeyboard() {
#if UTAU_HAS_MIDI && defined(_WIN32)
    // Windows MM has no virtual ports, and RtMidi only warns about it instead of throwing.
    std::cout << "MIDI: no virtual port here, skipped\n";
#elif UTAU_HAS_MIDI
    // A virtual port stands for the keyboard (CoreMIDI and ALSA have them; Windows MM has not).
    std::unique_ptr<RtMidiOut> keys;
    try {
        keys = std::make_unique<RtMidiOut>();
        keys->openVirtualPort("UTAU FLOSS test keys");
    } catch (const RtMidiError&) {
        std::cout << "MIDI: no virtual port here, skipped\n";
        return;
    }
    QString portName;
    check(waitFor([&portName]() {
              for (const QString& k : ui::MidiKeyboard::keyboards()) {
                  if (k.contains("UTAU FLOSS test keys")) portName = k;
              }
              return !portName.isEmpty();
          }, 2000),
          "MIDI: the virtual keyboard is not listed");
    if (portName.isEmpty()) return;

    ui::MidiKeyboard keyboard;
    std::vector<std::pair<int, int>> events; // (key, velocity); 0 = released
    QObject::connect(&keyboard, &ui::MidiKeyboard::keyPressed, &keyboard, [&events](int k, int v) { events.push_back({k, v}); });
    QObject::connect(&keyboard, &ui::MidiKeyboard::keyReleased, &keyboard, [&events](int k) { events.push_back({k, 0}); });
    keyboard.use(portName);
    check(keyboard.isOpen(), "MIDI: the keyboard does not open");
    wait(100);
    const auto send = [&keys](std::vector<unsigned char> m) { keys->sendMessage(&m); };
    send({0x90, 60, 100}); // C4 down
    send({0xF8});          // clock: ignored
    send({0x90, 60, 0});   // C4 up, as a note-on with velocity 0
    send({0x91, 64, 80});  // E4 down on channel 2
    send({0x81, 64, 0});   // E4 up
    send({0xB0, 64, 127}); // sustain pedal: ignored
    check(waitFor([&events]() { return events.size() >= 4; }, 2000), "MIDI: " + std::to_string(events.size()) + " of 4 keys arrived");
    wait(100);
    const std::vector<std::pair<int, int>> expected{{60, 100}, {60, 0}, {64, 80}, {64, 0}};
    check(events == expected, "MIDI: the keys arrived wrong (" + std::to_string(events.size()) + " events)");

    keyboard.use(QString());
    check(!keyboard.isOpen(), "MIDI: the keyboard stays open after choosing none");
#else
    check(!ui::MidiKeyboard::supported() && ui::MidiKeyboard::keyboards().isEmpty(), "MIDI: a build without MIDI lists keyboards");
#endif
}

/// Discord Rich Presence: the packets of its local protocol, which must match what Discord reads.
void discordFrames() {
    using ui::DiscordPresence;
    const QByteArray hello = DiscordPresence::encodeFrame(0, QJsonObject{{"v", 1}, {"client_id", "123"}});
    check(hello.size() > 8 && hello[0] == 0 && hello[4] == char(hello.size() - 8), "Discord: the header is two little-endian ints");
    QByteArray buffer = hello + DiscordPresence::encodeFrame(3, QJsonObject{{"n", 7}});
    int opcode = -1;
    QJsonObject payload;
    check(DiscordPresence::takeFrame(buffer, opcode, payload) && opcode == 0 && payload["client_id"] == "123", "Discord: the first frame");
    check(DiscordPresence::takeFrame(buffer, opcode, payload) && opcode == 3 && payload["n"] == 7 && buffer.isEmpty(), "Discord: the second frame");
    QByteArray half = hello.left(hello.size() - 2);
    check(!DiscordPresence::takeFrame(half, opcode, payload) && half.size() == hello.size() - 2, "Discord: half a frame waits");
    QByteArray junk(8, '\xff');
    check(!DiscordPresence::takeFrame(junk, opcode, payload) && junk.isEmpty(), "Discord: a length that is not the protocol is dropped");
    check(!DiscordPresence::socketCandidates().isEmpty(), "Discord: there are sockets to try");
    // What the profile says.
    ui::PresenceInfo info;
    info.activity = ui::PresenceActivity::Editing;
    info.project = "song.ust";
    info.singer = "Tainah";
    info.notes = 128;
    info.layers = 2;
    info.bpm = 120;
    ui::PresenceOptions options;
    options.timer = 1;
    QJsonObject a = DiscordPresence::buildActivity(info, options, 1000, 5000);
    check(a["details"].toString() == "Editing song.ust", "Discord: details " + a["details"].toString().toStdString());
    check(a["state"].toString() == QString::fromUtf8("Tainah · 128 notes · 2 layers · 120 BPM"), "Discord: state " + a["state"].toString().toStdString());
    check(a["timestamps"].toObject()["start"].toInteger() == 1000, "Discord: the timer since the program started");
    check(a["buttons"].toArray().size() == 2 &&
          a["buttons"].toArray()[0].toObject()["url"].toString() == "https://dorayakito.github.io/utau-floss/",
          "Discord: the website and download buttons");
    options.showProject = false;
    options.showSinger = false;
    options.showStats = false;
    options.showButton = false;
    options.timer = 0;
    a = DiscordPresence::buildActivity(info, options, 1000, 5000);
    check(a["details"].toString() == "Editing a project" && !a.contains("state") && !a.contains("timestamps") && !a.contains("buttons"),
          "Discord: what the user hides is not sent");
    check(!QJsonDocument(a).toJson().contains("song.ust") && !QJsonDocument(a).toJson().contains("Tainah"), "Discord: no name leaks");
    info.activity = ui::PresenceActivity::Playing;
    info.positionSec = 30;
    info.lengthSec = 90;
    a = DiscordPresence::buildActivity(info, options, 1000, 5000);
    check(a["timestamps"].toObject()["start"].toInteger() == 4970 && a["timestamps"].toObject()["end"].toInteger() == 5060, "Discord: playing counts down");
    info.portuguese = true;
    info.activity = ui::PresenceActivity::Exporting;
    check(DiscordPresence::buildActivity(info, options, 0, 0)["details"].toString() == "Exportando um projeto", "Discord: Portuguese");
    DiscordPresence presence;
    presence.setEnabled(false);
    check(!presence.isEnabled() && !presence.isReady(), "Discord: off stays off");
}

} // namespace

/// The showcase comes back from the project as it was, and the preferences go where the others are.
void showcaseInProject() {
    ui::ShowcaseStyle s;
    using S = ui::ShowcaseStyle;
    check(ui::showcaseToJson(s, {}).object.empty(), "showcase: the defaults take no space");
    check(ui::showcaseFromJson({}, {}) == s, "showcase: nothing saved gives the defaults");
    s.aspect = S::Aspect::Square; s.resolution = 1440; s.fps = 60;
    s.backgroundPath = "/songs/pictures/sky.png"; s.blur = 1; s.dim = 2;
    s.portraitPath = "/other/me.png"; s.portraitSize = 99; s.portraitSide = S::Side::Right; s.portraitReact = false;
    s.rollSeconds = 7.3; s.lyricSize = 120; s.lyricLayer = 1;
    s.visualizer = S::Visualizer::Ring; s.bars = 31; s.glow = false;
    // The layers: the stack, what shows, when and where.
    for (auto kind : {ui::LayerKind::Singer, ui::LayerKind::PianoRoll, ui::LayerKind::Lyrics, ui::LayerKind::Particles,
                      ui::LayerKind::Progress}) {
        s.setShown(kind, false);
    }
    ui::ShowcaseLayer picture;
    picture.kind = ui::LayerKind::Image; picture.name = "Logo"; picture.path = "/songs/pictures/logo.png";
    picture.start = 2.5; picture.end = 9.0; picture.offsetX = -12.5; picture.offsetY = 4.0; picture.scale = 150;
    picture.opacity = 60; picture.locked = true;
    ui::ShowcaseLayer words;
    words.kind = ui::LayerKind::Text; words.text = "Olá"; words.visible = false; words.color = QColor(10, 20, 30);
    s.layers.push_back(picture);
    s.layers.push_back(words);
    std::swap(s.layers[0], s.layers[1]); // the stack is in the order chosen, not the default one
    s.theme = "custom"; s.customColors = true;
    s.accentColor = QColor(1, 2, 3); s.secondColor = QColor(4, 5, 6); s.textColor = QColor(7, 8, 9);
    s.font = "Example"; s.titleSize = 77; s.lyricEffect = S::LyricEffect::Bounce; s.outline = true;
    s.particleShape = S::Particles::Petals; s.particleAmount = 12; s.rollOpacity = 13; s.noteRound = 14; s.vignette = 15;
    s.title = "Título"; s.subtitle = ""; s.ownTitle = s.ownSubtitle = true; // a subtitle erased by hand stays erased
    s.rangeStart = 1.5; s.rangeEnd = 20.1;
    s.lyricEdits.insert(ui::ShowcaseSource::noteId(1, 480, 60), {"zé", core::ShowcaseSyllable::Break::SameLine});
    s.lyricEdits.insert(ui::ShowcaseSource::noteId(0, 5, 61), {"", core::ShowcaseSyllable::Break::Auto});

    core::UflossDocument doc, back;
    std::string error;
    doc.showcase = ui::showcaseToJson(s, "/songs");
    check(core::parseUfloss(core::serializeUfloss(doc, "/songs"), "/songs", back, error), "showcase: the project opens");
    check(ui::showcaseFromJson(back.showcase, "/songs") == s, "showcase: every choice comes back");
    check(ui::showcaseFromJson(back.showcase, "/new").backgroundPath == "/new/pictures/sky.png", "showcase: pictures move with the project");
    check(ui::showcaseFromJson(back.showcase, "/new").layers[ui::ShowcaseStyle::defaultLayers(S::Visualizer::Bars).size()].path == "/new/pictures/logo.png",
          "showcase: a layer's picture moves with the project");
    // Before layers, the switches of the look are read as layers; a built-in layer the list does not name is hidden.
    core::json::Value old;
    check(core::json::parse(R"({"pianoRoll":false,"visualizer":"off","particles":false})", old, error), "showcase: old flags");
    const ui::ShowcaseStyle oldStyle = ui::showcaseFromJson(old, {});
    check(!oldStyle.shows(ui::LayerKind::PianoRoll) && !oldStyle.shows(ui::LayerKind::Visualizer) &&
              !oldStyle.shows(ui::LayerKind::Particles) && oldStyle.shows(ui::LayerKind::Singer),
          "showcase: old flags become layers");
    check(core::json::parse(R"({"layers":[{"kind":"title"},{"kind":"title","visible":false},{"kind":"future"},{"kind":"text","text":"x"}]})",
                            old, error), "showcase: a short list");
    const ui::ShowcaseStyle shortList = ui::showcaseFromJson(old, {});
    check(shortList.layers.size() == ui::ShowcaseStyle::defaultLayers(S::Visualizer::Bars).size() + 1 && shortList.shows(ui::LayerKind::Title) &&
              !shortList.shows(ui::LayerKind::Singer) && shortList.layers[1].text == "x",
          "showcase: the list names what shows; the others are hidden, unknown kinds are left out");
    core::json::Value bad;
    check(core::json::parse(R"({"aspect":9,"resolution":1e99,"framesPerSecond":12,"accentColor":"x","lyricTrack":-7,"pianoRollSeconds":1e999,
        "lyricEdits":[{"track":-1,"tick":0,"key":60},{"track":0,"tick":1e99,"key":60},3]})", bad, error), "showcase: bad values");
    check(ui::showcaseFromJson(bad, {}) == ui::ShowcaseStyle{}, "showcase: bad values give the defaults");

    // Where a layer is: moved and scaled around its own center, and only the ones with a place of their own have one.
    {
        ui::ShowcaseStyle plain;
        auto probe = std::make_shared<ui::ShowcaseSource>();
        probe->duration = 10.0;
        ui::ShowcaseScene scene(probe);
        scene.setStyle(plain);
        const QSizeF frame(plain.frameSize());
        const int singer = 3; // the default stack: background, particles, vignette, singer...
        check(plain.layers[singer].kind == ui::LayerKind::Singer, "layers: the default stack");
        const QRectF at = scene.hitRect(singer, frame);
        check(!at.isEmpty() && std::abs(at.center().x() - frame.width() / 2) < 0.5, "layers: the singer is in the middle");
        check(scene.hitRect(0, frame).isEmpty(), "layers: the background has no place of its own");
        ui::ShowcaseStyle away = plain;
        away.layers[singer].offsetX = 10.0;
        away.layers[singer].scale = 50;
        scene.setStyle(away);
        const QRectF moved = scene.hitRect(singer, frame);
        check(std::abs(moved.center().x() - (frame.width() / 2 + frame.width() * 0.1)) < 0.5 &&
                  std::abs(moved.width() - at.width() / 2) < 0.5,
              "layers: moved by a percent of the frame, scaled around its center");
        // The ring goes around the singer from behind, and nothing is written for a stack in its default order.
        ui::ShowcaseStyle ring = plain;
        ring.setVisualizer(S::Visualizer::Ring);
        check(ring.layers[3].kind == ui::LayerKind::Visualizer && ring.layers[4].kind == ui::LayerKind::Singer, "layers: the ring is behind the singer");
        const core::json::Value ringFile = ui::showcaseToJson(ring, {});
        check(!ringFile.object.contains("layers") && ui::showcaseFromJson(ringFile, {}) == ring, "layers: a ring comes back as it was");
        ring.setVisualizer(S::Visualizer::Bars);
        check(ring == plain, "layers: the bars go back in front");
        // A layer is drawn only while it shows.
        ui::ShowcaseStyle only = plain;
        for (auto& l : only.layers) l.visible = false;
        ui::ShowcaseLayer title;
        title.kind = ui::LayerKind::Text; title.text = "MMMM"; title.color = Qt::red; title.start = 2.0; title.end = 5.0;
        only.layers.push_back(title);
        scene.setStyle(only);
        const auto reds = [&scene](double t) {
            QImage img(270, 480, QImage::Format_RGB32);
            img.fill(Qt::black);
            { QPainter p(&img); scene.paint(p, img.size(), t); }
            int n = 0;
            for (int y = 0; y < img.height(); ++y) for (int x = 0; x < img.width(); ++x) n += qRed(img.pixel(x, y)) > 200;
            return n;
        };
        check(reds(1.0) == 0 && reds(3.0) > 20 && reds(6.0) == 0, "layers: a text shows in its own color, in its own time");
        ui::ShowcaseLayer timed;
        timed.start = 2.0;
        timed.end = 5.0;
        check(!timed.activeAt(1.9) && timed.activeAt(2.0) && timed.activeAt(4.9) && !timed.activeAt(5.0), "layers: from, to");
        timed.end = 0.0;
        check(timed.activeAt(500.0), "layers: to 0 is until the end");
        timed.visible = false;
        check(!timed.activeAt(3.0), "layers: a hidden layer does not show");
    }

    // The gestures, on the widgets alone: the window would write the preferences.
    {
        const auto mouse = [](QWidget& w, QEvent::Type type, QPointF at) {
            QMouseEvent e(type, at, w.mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
            QCoreApplication::sendEvent(&w, &e);
        };
        const auto drag = [&mouse](QWidget& w, QPointF from, QPointF to) {
            mouse(w, QEvent::MouseButtonPress, from);
            mouse(w, QEvent::MouseMove, to);
            mouse(w, QEvent::MouseButtonRelease, to);
        };
        ui::ShowcaseStyle style;
        ui::ShowcaseLayer label;
        label.kind = ui::LayerKind::Text; label.text = "MMMM"; label.start = 2.0; label.end = 5.0;
        style.layers.push_back(label);
        const int top = static_cast<int>(style.layers.size()) - 1;

        // 100 pixels a second, from x = 156; the front layer is the first row, below the ruler.
        ui::ShowcaseTimeline timeline;
        timeline.resize(1168, 300);
        timeline.setLayers(style.layers, 10.0, -1);
        int layer = -1, toggled = -1;
        double start = -1.0, end = -1.0;
        QObject::connect(&timeline, &ui::ShowcaseTimeline::shownToggled, [&](int i) { toggled = i; });
        QObject::connect(&timeline, &ui::ShowcaseTimeline::timingChanged, [&](int i, double a, double b) { layer = i; start = a; end = b; });
        const auto timed = [&](double a, double b) { return layer == top && std::abs(start - a) < 0.02 && std::abs(end - b) < 0.02; };
        drag(timeline, {456, 34}, {556, 34});
        check(timed(3.0, 6.0), "timeline: the bar is moved");
        drag(timeline, {456, 34}, {2000, 34});
        check(timed(7.0, 10.0), "timeline: a layer stays inside the song");
        drag(timeline, {356, 34}, {406, 34});
        check(timed(2.5, 5.0), "timeline: the start is trimmed");
        drag(timeline, {656, 34}, {100, 34});
        check(timed(2.0, 2.1), "timeline: the end stays after the start");
        mouse(timeline, QEvent::MouseButtonPress, {11, 34});
        check(toggled == top, "timeline: the dot hides the layer");

        auto song = std::make_shared<ui::ShowcaseSource>();
        song->duration = 10.0;
        ui::ShowcaseScene scene(song);
        scene.setStyle(style);
        ui::ShowcasePreview preview(scene);
        preview.resize(540, 960); // half of the frame
        preview.setTime(3.0);
        preview.grab();
        int picked = -1;
        QPointF offset;
        QObject::connect(&preview, &ui::ShowcasePreview::layerPicked, [&](int i) { picked = i; });
        QObject::connect(&preview, &ui::ShowcasePreview::layerMoved, [&](int, double x, double y) { offset = {x, y}; });
        const QPointF at = scene.hitRect(top, QSizeF(540, 960)).center();
        drag(preview, at, at + QPointF(54, -96));
        check(picked == top && offset == QPointF(10.0, -10.0), "preview: a layer is dragged by what it moved on the frame");
        style.layers.back().locked = true;
        scene.setStyle(style);
        timeline.setLayers(style.layers, 10.0, -1);
        offset = {};
        layer = -1;
        drag(preview, at, at + QPointF(54, -96));
        drag(timeline, {456, 34}, {556, 34});
        check(offset.isNull() && layer == -1, "layers: a locked one does not move");
    }

    // The window opens with what was saved, does not call it a change, and says when there is one.
    auto source = std::make_shared<ui::ShowcaseSource>();
    source->projectName = "song";
    source->duration = 30.0;
    source->layers.resize(2);
    source->layers[0].singer = "EDDIE";
    source->notes.push_back({0.0, 1.0, 60, "a", 0, 0});
    audio::AudioPlayer player;
    int changes = 0;
    ui::ShowcaseDialog dialog(source, player, {}, {}, s);
    QObject::connect(&dialog, &ui::ShowcaseDialog::styleChanged, [&changes]() { ++changes; });
    check(dialog.style() == s, "showcase: the window shows the project's choices");
    check(changes == 0, "showcase: opening it changes nothing");
    ui::ShowcaseStyle kept;
    kept.lyricEdits = s.lyricEdits;
    ui::ShowcaseDialog fresh(source, player, {}, {}, kept);
    check(fresh.style().title == "song" && fresh.style().subtitle == "EDDIE" && !fresh.style().ownTitle && fresh.style().rangeEnd == 0.0,
          "showcase: the title follows the project until it is written");

    // The preferences: the same place as the rest of the program's, which exists on every system.
    check(ui::showcaseSettings().fileName() == QSettings("utau-rt", "utau-rt").fileName(), "showcase: preferences in the program's file");
}

/// A recovery copy is offered only once its program is gone, and never after it closed properly.
void recoveryCopies() {
    QTemporaryDir folder;
    core::UflossDocument project;
    project.project.tracks.front().name = "Recovered";
    ui::RecoveryStore next(folder.path());
    QString left;
    {
        ui::RecoveryStore running(folder.path());
        check(running.write(project, QString()), "a recovery copy is written");
        check(next.orphans().empty(), "the copy of a running program is not offered");
        left = running.file();
    } // gone without clear(), as in a crash
    const auto found = next.orphans();
    check(found.size() == 1 && found.front().file == left && found.front().originalPath.isEmpty(), "a crash leaves it");
    next.discard(left);
    check(next.orphans().empty() && !QFile::exists(left), "discarded");
    {
        ui::RecoveryStore closed(folder.path());
        check(closed.write(project, QString()), "written again");
        closed.clear();
    }
    check(next.orphans().empty(), "nothing after a proper close");
    // A copy left by a version that wrote .ust is still offered.
    const QString old = folder.filePath("1-old.recovery.ust");
    check(core::saveUstFile(old.toStdString(), project.project) && core::writeFileAtomically((old + ".origin").toStdString(), ""),
          "an old copy");
    check(next.orphans().size() == 1 && next.orphans().front().file == old, "an old .ust copy is offered");
}

/// A BMP's flat background goes, but the same color closed inside the figure stays.
void portraitBackground() {
    QImage picture(9, 9, QImage::Format_RGB32);
    picture.fill(Qt::white);
    for (int i = 2; i <= 6; ++i) {
        for (int j = 2; j <= 6; ++j) picture.setPixel(i, j, qRgb(200, 0, 0));
    }
    picture.setPixel(4, 4, qRgb(255, 255, 255));
    const QImage cut = ui::cutBackground(picture);
    check(qAlpha(cut.pixel(0, 0)) == 0 && qAlpha(cut.pixel(8, 8)) == 0, "the background is cut");
    check(cut.pixel(4, 4) == qRgb(255, 255, 255) && cut.pixel(2, 2) == qRgb(200, 0, 0), "the figure stays whole");
}

/// The pictures window: one rule per color, saved as portraits.yaml with a chosen file copied in.
void portraitDialog() {
    QTemporaryDir bankDir, outside;
    QImage picture(120, 200, QImage::Format_RGB32);
    picture.fill(Qt::darkGreen);
    const QString source = outside.filePath("stand.bmp");
    check(picture.save(source), "a picture to choose");
    core::Voicebank bank;
    bank.name = "Test";
    bank.rootDir = bankDir.path().toStdString();
    bank.portraits.fallback.portrait = source.toStdString(); // as just chosen in the window
    const QString shot = qEnvironmentVariable("UTAU_PORTRAIT_SHOT");
    QTimer::singleShot(300, [&]() {
        QWidget* dialog = QApplication::activeModalWidget();
        check(dialog != nullptr, "the pictures window opens");
        if (!dialog) return;
        for (auto* b : dialog->findChildren<QPushButton*>()) {
            if (b->text() == "One rule per color") b->click();
        }
        if (!shot.isEmpty()) dialog->grab().save(shot);
        for (auto* b : dialog->findChildren<QPushButton*>()) {
            if (b->text().contains("Save")) b->click();
        }
    });
    check(ui::showPortraitMapDialog(nullptr, bank, {"Power", "Soft"}), "saved");
    check(bank.portraits.rules.size() == 2 && bank.portraits.fallback.portrait == "portraits/stand.bmp", "rules and the copy");
    check(QFile::exists(bankDir.filePath("portraits/stand.bmp")) && QFile::exists(bankDir.filePath("portraits.yaml")),
          "the files are in the voicebank");
}

/// Every transition ends on the new picture, and a change in the middle of one is taken.
void portraitTransitions() {
    ui::PianoRollWidget roll;
    roll.resize(900, 500);
    roll.show();
    const auto solid = [](QColor c) { QPixmap p(160, 300); p.fill(c); return p; };
    const auto painted = [&roll]() {
        QImage image(600, 400, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter p(&image);
        roll.paintPortrait(p, image.rect());
        p.end();
        return image;
    };
    const QPoint inside(590, 390); // the pictures sit at the bottom right
    for (int t = 0; t <= 4; ++t) {
        const std::string which = "transition " + std::to_string(t);
        roll.setPortraitTransition(static_cast<ui::PianoRollWidget::PortraitTransition>(t));
        roll.setPortrait(solid(Qt::red), 1.0);
        wait(400);
        check(painted().pixelColor(inside) == QColor(Qt::red), which + " starts");
        roll.setPortrait(solid(Qt::blue), 1.0);
        wait(120);
        const QColor half = painted().pixelColor(inside);
        check(t == 0 ? half == QColor(Qt::blue) : half != QColor(Qt::black), which + " is never empty");
        roll.setPortrait(solid(Qt::green), 1.0); // in the middle of the other one
        wait(400);
        check(painted().pixelColor(inside) == QColor(Qt::green), which + " ends on the new picture");
    }
}

/// The offscreen platform warns about what it cannot do (window size hints); that is not a failure.
void quietOffscreen(QtMsgType type, const QMessageLogContext&, const QString& message) {
    if (message.contains("propagateSizeHints") || message.contains("font family") || message.contains("QOpenGLWidget")) return;
    if (type != QtDebugMsg) std::cerr << message.toStdString() << '\n';
}

int main(int argc, char** argv) {
    qInstallMessageHandler(quietOffscreen);
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    // Nothing the windows write reaches the user's own settings and themes.
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("utau-rt-tests");
    QCoreApplication::setApplicationName("utau-rt-ui-tests");
    QApplication app(argc, argv);
    ui::applyAppStyle(app); // the program's own style: its buttons are not the size Qt's are
    ui::installAccessibleNames(app);
    ui::installRedoKey(app);

    accessibleNames();
    flowLayout();
    themePreview();
    phonemizerBuilder();
    playheadCamera();
    midiKeyboard();
    vibratoStroke();
    loopMarking();
    playheadBrush();
    bugReports();
    settingsDialog();
    translations();
    detachedResize();
    rangeSelection();
    redoKey();
    showcaseHistory();
    discordFrames();
    showcaseInProject();
    recoveryCopies();
    portraitBackground();
    portraitDialog();
    portraitTransitions();

    if (failures > 0) {
        std::cerr << failures << " UI test(s) failed\n";
        return 1;
    }
    std::cout << "UI tests passed\n";
    return 0;
}
