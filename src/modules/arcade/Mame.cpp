#include "Mame.h"
#include "../../input/ControllerProfile.h"
#include "../../util/Flatpak.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace mame {

namespace {

// MAME's own keys (and mouse and gun buttons) for players 1 to 4's buttons 1
// to 8, coin and start, its inpttype.ipp's: kept beside a pad's Arcade
// Buttons, which take the place of MAME's whole sequence. Players 5 and 6
// have none.
const char *const kKeyButtons[4][8] = {
    { "KEYCODE_LCONTROL OR MOUSECODE_1_BUTTON1 OR GUNCODE_1_BUTTON1",
      "KEYCODE_LALT OR MOUSECODE_1_BUTTON3 OR GUNCODE_1_BUTTON2",
      "KEYCODE_SPACE OR MOUSECODE_1_BUTTON2", "KEYCODE_LSHIFT", "KEYCODE_Z", "KEYCODE_X", "KEYCODE_C", "KEYCODE_V" },
    { "KEYCODE_A OR MOUSECODE_2_BUTTON1 OR GUNCODE_2_BUTTON1",
      "KEYCODE_S OR MOUSECODE_2_BUTTON3 OR GUNCODE_2_BUTTON2",
      "KEYCODE_Q OR MOUSECODE_2_BUTTON2", "KEYCODE_W", "KEYCODE_E", nullptr, nullptr, nullptr },
    { "KEYCODE_RCONTROL OR GUNCODE_3_BUTTON1", "KEYCODE_RSHIFT OR GUNCODE_3_BUTTON2", "KEYCODE_ENTER",
      nullptr, nullptr, nullptr, nullptr, nullptr },
    { "KEYCODE_0PAD", "KEYCODE_DELPAD", "KEYCODE_ENTERPAD", nullptr, nullptr, nullptr, nullptr, nullptr },
};
const char *const kKeyCoins[4] = { "KEYCODE_5", "KEYCODE_6", "KEYCODE_7", "KEYCODE_8" };
const char *const kKeyStarts[4] = { "KEYCODE_1", "KEYCODE_2", "KEYCODE_3", "KEYCODE_4" };

// One of a player's Arcade Buttons (from 0) as its port in a MAME config:
// <port type="P1_BUTTON3">, with MAME's keys for it and the joystick's input.
QString arcadePort(int player, int input, const QString &joystickInput) {
    const bool keys = player < 4;
    QString type;
    const char *key = nullptr;
    if (input == controllers::kArcadeCoin) {
        type = QStringLiteral("COIN%1").arg(player + 1);
        key = keys ? kKeyCoins[player] : nullptr;
    } else if (input == controllers::kArcadeStart) {
        type = QStringLiteral("START%1").arg(player + 1);
        key = keys ? kKeyStarts[player] : nullptr;
    } else {
        type = QStringLiteral("P%1_BUTTON%2").arg(player + 1).arg(input + 1);
        key = keys ? kKeyButtons[player][input] : nullptr;
    }
    QStringList seq;
    if (key)
        seq << QLatin1String(key);
    if (!joystickInput.isEmpty())
        seq << QStringLiteral("JOYCODE_%1_%2").arg(player + 1).arg(joystickInput);
    return QStringLiteral("            <port type=\"%1\">\n"
                          "                <newseq type=\"standard\">%2</newseq>\n"
                          "            </port>\n")
        .arg(type, seq.isEmpty() ? QStringLiteral("NONE") : seq.join(QStringLiteral(" OR ")));
}

// The words that end a company's name without telling it apart from the
// company itself: where its arm was ("Nintendo of America", "Data East USA",
// "Technos Japan") and its legal form or line of trade ("Taito Corporation",
// "Video System Co.", "Sega Enterprises", "Midway Manufacturing").
const char *const kCompanyEndings[] = {
    "of America", "America", "USA", "U.S.A.", "US", "U.S.", "of Europe", "Europe", "UK", "U.K.",
    "of Japan", "Japan", "of Korea", "Korea", "Taiwan", "Hong Kong", "Asia", "Ireland",
    "Deutschland", "Germany", "France", "Italia", "Italy", "Espana", "Spain", "do Brasil", "Brasil",
    "Brazil", "Australia", "Canada",
    "Corporation", "Corp.", "Corp", "Company", "Co.", "Co", "Limited", "Ltd.", "Ltd", "Inc.", "Inc",
    "Incorporated", "GmbH", "S.A.", "SA", "S.L.", "S.R.L.", "SRL", "S.p.A.", "B.V.", "Pty", "K.K.",
    "PLC", "LLC", "Industries", "Industry", "Industrial", "Manufacturing", "Mfg.", "Enterprises",
    "Electronics", "Amusements", "Amusement", "International", "Trading",
};
// A company's names that aren't its name and an ending: after a merger, or
// for its arm in another country.
const std::pair<const char *, const char *> kCompanyNames[] = {
    { "SNK Playmore", "SNK" }, { "Bally Midway", "Midway" }, { "Midway Games", "Midway" },
    { "Atari Games", "Atari" }, { "Bandai Namco", "Namco" }, { "Namco Bandai", "Namco" },
    { "Sega Sammy", "Sega" }, { "American Sammy", "Sammy" },
};

// Whether name starts with words, whole words, in any case.
bool startsWithWords(const QString &name, const QString &words) {
    return name.startsWith(words, Qt::CaseInsensitive)
           && (name.size() == words.size() || !name.at(words.size()).isLetterOrNumber());
}

// The company a maker's name is one of: "Nintendo of America" and "Nintendo"
// are Nintendo, "SNK Playmore" SNK, "Taito America Corporation" Taito.
QString companyOf(QString maker) {
    // Each ending with the space before it, made once: this is asked of
    // every game as the list is indexed.
    static const QStringList endings = [] {
        QStringList list;
        for (const char *ending : kCompanyEndings)
            list << QLatin1Char(' ') + QLatin1String(ending);
        return list;
    }();
    for (bool shorter = true; shorter;) {
        shorter = false;
        maker = maker.trimmed();
        while (maker.endsWith(QLatin1Char(',')) || maker.endsWith(QLatin1Char('&')))
            maker = maker.chopped(1).trimmed();
        for (const QString &end : endings) {
            // Never the whole name: "Universal" stays Universal.
            if (maker.size() > end.size() && maker.endsWith(end, Qt::CaseInsensitive)) {
                maker.chop(end.size());
                shorter = true;
                break;
            }
        }
    }
    for (const auto &[name, company] : kCompanyNames) {
        if (startsWithWords(maker, QLatin1String(name)))
            return QLatin1String(company);
    }
    return maker;
}

} // namespace

QString programPath(const QString &dataRoot) {
#ifdef Q_OS_WIN
    const QString exe = QStringLiteral("mame.exe");
#else
    const QString exe = QStringLiteral("mame");
#endif
    const QFileInfo dropIn(dataRoot + QStringLiteral("/bin/") + exe);
    if (dropIn.isFile() && dropIn.isExecutable())
        return dropIn.absoluteFilePath();
    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("mame"));
    if (!onPath.isEmpty())
        return onPath;
    QStringList places;
#ifdef Q_OS_WIN
    // The one Settings → Arcade → MAME downloaded, MAME's own folder
    // unpacked beside OSD/OS, or where its builds are commonly unpacked.
    const QString appDir = QCoreApplication::applicationDirPath();
    places << downloadedMame(dataRoot)
           << appDir + QStringLiteral("/mame.exe") << appDir + QStringLiteral("/MAME/mame.exe")
           << appDir + QStringLiteral("/mame/mame.exe") << QStringLiteral("C:/mame/mame.exe")
           << QStringLiteral("C:/MAME/mame.exe")
           << qEnvironmentVariable("ProgramFiles") + QStringLiteral("/MAME/mame.exe");
#else
    // Debian's; the BSDs' packages and Homebrew's, off a PATH that doesn't
    // reach them.
    places << QStringLiteral("/usr/games/mame") << QStringLiteral("/usr/local/bin/mame")
           << QStringLiteral("/opt/homebrew/bin/mame");
#endif
    for (const QString &place : std::as_const(places)) {
        const QFileInfo program(place);
        if (program.isFile() && program.isExecutable())
            return program.absoluteFilePath();
    }
#ifdef Q_OS_LINUX
    // Flathub's, last: on SteamOS, whose system takes no package, the one
    // Discover installs.
    return flatpak::launcher(QLatin1String(kFlatpakId));
#else
    return QString();
#endif
}

QString downloadedMame(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/mame/mame.exe");
}

QString pluginsFolder(const QString &program) {
    // Flathub's MAME has its plugins in its own files (its /app).
    if (const QString files = flatpak::filesOf(program); !files.isEmpty()) {
        const QString plugins = files + QStringLiteral("/share/mame/plugins");
        return QFileInfo::exists(plugins + QStringLiteral("/hiscore/init.lua")) ? plugins : QString();
    }
    QStringList candidates;
    if (!program.isEmpty()) {
        const QFileInfo info(program);
        for (const QString &dir : { info.absolutePath(), QFileInfo(info.canonicalFilePath()).absolutePath() }) {
            candidates << dir + QStringLiteral("/../share/games/mame/plugins")
                       << dir + QStringLiteral("/../share/mame/plugins")
                       << dir + QStringLiteral("/plugins");
        }
    }
    candidates << QStringLiteral("/usr/share/games/mame/plugins")
               << QStringLiteral("/usr/local/share/games/mame/plugins");
    for (const QString &candidate : std::as_const(candidates)) {
        if (QFileInfo::exists(candidate + QStringLiteral("/hiscore/init.lua")))
            return QDir::cleanPath(candidate);
    }
    return QString();
}

int Dip::valueOf(const QString &name) const {
    for (const auto &value : values) {
        if (value.first == name)
            return value.second;
    }
    return defaultValue;
}

QString Dip::defaultName() const {
    for (const auto &value : values) {
        if (value.second == defaultValue)
            return value.first;
    }
    return QString();
}

bool isDifficulty(const QString &dipName) {
    const QString name = dipName.trimmed().toLower();
    return name == QLatin1String("difficulty") || name == QLatin1String("game difficulty")
           || name == QLatin1String("difficulty level");
}

QVariantMap Machine::toVariant() const {
    QVariantMap map{ { QStringLiteral("description"), description } };
    // Only what a machine has, to keep the cache short.
    const auto put = [&map](const char *key, const QString &value) {
        if (!value.isEmpty())
            map.insert(QLatin1String(key), value);
    };
    put("year", year);
    put("manufacturer", manufacturer);
    put("cloneof", cloneOf);
    put("sourcefile", sourceFile);
    put("status", status);
    if (players > 0)
        map.insert(QStringLiteral("players"), players);
    if (rotate != 0)
        map.insert(QStringLiteral("rotate"), rotate);
    if (width > 0 && height > 0) {
        map.insert(QStringLiteral("width"), width);
        map.insert(QStringLiteral("height"), height);
    }
    if (refresh > 0)
        map.insert(QStringLiteral("refresh"), refresh);
    // One screen is what a machine with a size has, unless said.
    if (screens > 1)
        map.insert(QStringLiteral("screens"), screens);
    if (difficulty.isValid()) {
        QVariantList values;
        for (const auto &value : difficulty.values)
            values << QVariant(QVariantList{ value.first, value.second });
        map.insert(QStringLiteral("difficulty"), QVariantMap{ { QStringLiteral("tag"), difficulty.tag },
                                                              { QStringLiteral("mask"), difficulty.mask },
                                                              { QStringLiteral("default"), difficulty.defaultValue },
                                                              { QStringLiteral("values"), values } });
    }
    if (bios)
        map.insert(QStringLiteral("bios"), true);
    if (device)
        map.insert(QStringLiteral("device"), true);
    if (!runnable)
        map.insert(QStringLiteral("runnable"), false);
    return map;
}

Machine Machine::fromVariant(const QString &name, const QVariantMap &map) {
    Machine m;
    m.name = name;
    m.description = map.value(QStringLiteral("description")).toString();
    m.year = map.value(QStringLiteral("year")).toString();
    m.manufacturer = map.value(QStringLiteral("manufacturer")).toString();
    m.cloneOf = map.value(QStringLiteral("cloneof")).toString();
    m.sourceFile = map.value(QStringLiteral("sourcefile")).toString();
    m.status = map.value(QStringLiteral("status")).toString();
    m.players = map.value(QStringLiteral("players")).toInt();
    m.rotate = map.value(QStringLiteral("rotate")).toInt();
    m.width = map.value(QStringLiteral("width")).toInt();
    m.height = map.value(QStringLiteral("height")).toInt();
    m.refresh = map.value(QStringLiteral("refresh")).toDouble();
    m.screens = map.value(QStringLiteral("screens"), m.width > 0 && m.height > 0 ? 1 : 0).toInt();
    const QVariantMap dip = map.value(QStringLiteral("difficulty")).toMap();
    m.difficulty.tag = dip.value(QStringLiteral("tag")).toString();
    m.difficulty.mask = dip.value(QStringLiteral("mask")).toInt();
    m.difficulty.defaultValue = dip.value(QStringLiteral("default")).toInt();
    for (const QVariant &v : dip.value(QStringLiteral("values")).toList()) {
        const QVariantList pair = v.toList();
        if (pair.size() == 2)
            m.difficulty.values.append({ pair.at(0).toString(), pair.at(1).toInt() });
    }
    m.bios = map.value(QStringLiteral("bios")).toBool();
    m.device = map.value(QStringLiteral("device")).toBool();
    m.runnable = map.value(QStringLiteral("runnable"), true).toBool();
    return m;
}

void ListXmlReader::reset() {
    m_xml.clear();
    m_done.clear();
    m_machine = Machine();
    m_inMachine = false;
    m_depth = 0;
    m_hadDisplay = false;
    m_inDifficulty = false;
    m_field.clear();
    m_text.clear();
    m_build.clear();
}

void ListXmlReader::addData(const QByteArray &chunk) {
    m_xml.addData(chunk);
    read();
}

QList<Machine> ListXmlReader::take() {
    QList<Machine> done;
    done.swap(m_done);
    return done;
}

bool ListXmlReader::failed() const {
    return m_xml.hasError() && m_xml.error() != QXmlStreamReader::PrematureEndOfDocumentError;
}

void ListXmlReader::read() {
    static const QSet<QString> kText = { QStringLiteral("description"), QStringLiteral("year"),
                                         QStringLiteral("manufacturer") };
    while (!m_xml.atEnd()) {
        const QXmlStreamReader::TokenType token = m_xml.readNext();
        if (token == QXmlStreamReader::Invalid)
            break;   // the end of what has come so far, or not XML
        if (token == QXmlStreamReader::StartElement) {
            const QStringView name = m_xml.name();
            const QXmlStreamAttributes attrs = m_xml.attributes();
            if (!m_inMachine) {
                if (name == QLatin1String("mame")) {
                    m_build = attrs.value(QLatin1String("build")).toString();
                } else if (name == QLatin1String("machine")) {
                    m_inMachine = true;
                    m_depth = 0;
                    m_hadDisplay = false;
                    m_inDifficulty = false;
                    m_machine = Machine();
                    m_machine.name = attrs.value(QLatin1String("name")).toString();
                    m_machine.cloneOf = attrs.value(QLatin1String("cloneof")).toString();
                    m_machine.sourceFile = attrs.value(QLatin1String("sourcefile")).toString();
                    m_machine.bios = attrs.value(QLatin1String("isbios")) == QLatin1String("yes");
                    m_machine.device = attrs.value(QLatin1String("isdevice")) == QLatin1String("yes");
                    m_machine.runnable = attrs.value(QLatin1String("runnable")) != QLatin1String("no");
                    m_field.clear();
                }
                continue;
            }
            ++m_depth;
            // The difficulty's settings: a dipvalue each, its default said.
            if (m_depth == 2 && m_inDifficulty && name == QLatin1String("dipvalue")) {
                const int value = attrs.value(QLatin1String("value")).toInt();
                m_machine.difficulty.values.append({ attrs.value(QLatin1String("name")).toString(), value });
                if (attrs.value(QLatin1String("default")) == QLatin1String("yes"))
                    m_machine.difficulty.defaultValue = value;
            }
            if (m_depth != 1)
                continue;
            const QString element = name.toString();
            if (kText.contains(element)) {
                m_field = element;
                m_text.clear();
            } else if (element == QLatin1String("display")) {
                // The first screen's, for a game with several.
                if (!m_hadDisplay) {
                    m_machine.rotate = attrs.value(QLatin1String("rotate")).toInt();
                    m_machine.width = attrs.value(QLatin1String("width")).toInt();
                    m_machine.height = attrs.value(QLatin1String("height")).toInt();
                    m_machine.refresh = attrs.value(QLatin1String("refresh")).toDouble();
                }
                m_hadDisplay = true;
                ++m_machine.screens;
            } else if (element == QLatin1String("input")) {
                m_machine.players = attrs.value(QLatin1String("players")).toInt();
            } else if (element == QLatin1String("driver")) {
                m_machine.status = attrs.value(QLatin1String("status")).toString();
            } else if (element == QLatin1String("dipswitch") && m_machine.difficulty.tag.isEmpty()
                       && isDifficulty(attrs.value(QLatin1String("name")).toString())) {
                // Its port's tag as MAME's own cfg file names it, from the
                // machine's root.
                QString tag = attrs.value(QLatin1String("tag")).toString();
                if (!tag.isEmpty() && !tag.startsWith(QLatin1Char(':')))
                    tag.prepend(QLatin1Char(':'));
                m_machine.difficulty.tag = tag;
                m_machine.difficulty.mask = attrs.value(QLatin1String("mask")).toInt();
                m_inDifficulty = true;
            }
        } else if (token == QXmlStreamReader::Characters) {
            if (m_inMachine && m_depth == 1 && !m_field.isEmpty())
                m_text += m_xml.text();
        } else if (token == QXmlStreamReader::EndElement) {
            if (!m_inMachine)
                continue;
            if (m_depth == 0) {
                // </machine>
                m_inMachine = false;
                if (!m_machine.name.isEmpty())
                    m_done.append(m_machine);
                continue;
            }
            if (m_depth == 1 && m_inDifficulty) {
                // </dipswitch>: one with a single setting is none to choose.
                m_inDifficulty = false;
                if (!m_machine.difficulty.isValid())
                    m_machine.difficulty = Dip();
            }
            if (m_depth == 1 && !m_field.isEmpty()) {
                const QString value = m_text.trimmed();
                if (m_field == QLatin1String("description"))
                    m_machine.description = value;
                else if (m_field == QLatin1String("year"))
                    m_machine.year = value;
                else
                    m_machine.manufacturer = value;
                m_field.clear();
                m_text.clear();
            }
            --m_depth;
        }
    }
}

QByteArray withDip(const QByteArray &cfg, const QString &system, const Dip &dip, int value) {
    const int wanted = value & dip.mask;
    const bool atDefault = wanted == (dip.defaultValue & dip.mask);
    const auto port = [&](QXmlStreamWriter &w) {
        w.writeEmptyElement(QStringLiteral("port"));
        w.writeAttribute(QStringLiteral("tag"), dip.tag);
        w.writeAttribute(QStringLiteral("type"), QStringLiteral("DIPSWITCH"));
        w.writeAttribute(QStringLiteral("mask"), QString::number(dip.mask));
        w.writeAttribute(QStringLiteral("defvalue"), QString::number(dip.defaultValue));
        w.writeAttribute(QStringLiteral("value"), QString::number(wanted));
    };
    const auto fresh = [&] {
        QByteArray made;
        QXmlStreamWriter w(&made);
        w.setAutoFormatting(true);
        w.setAutoFormattingIndent(4);
        w.writeStartDocument();
        w.writeStartElement(QStringLiteral("mameconfig"));
        w.writeAttribute(QStringLiteral("version"), QStringLiteral("10"));
        w.writeStartElement(QStringLiteral("system"));
        w.writeAttribute(QStringLiteral("name"), system);
        w.writeStartElement(QStringLiteral("input"));
        port(w);
        w.writeEndDocument();
        return made;
    };
    // No file, and the board's own setting: none is needed for it.
    if (cfg.trimmed().isEmpty())
        return atDefault ? cfg : fresh();

    QByteArray out;
    QXmlStreamWriter w(&out);
    w.setAutoFormatting(true);
    w.setAutoFormattingIndent(4);

    QXmlStreamReader r(cfg);
    // Where the reader is: in the game's system element, in its input, and
    // whether the port is written yet.
    int depth = 0;
    bool inSystem = false, inInput = false, written = false;
    int skipping = 0;   // within a port of the switch's, left out
    // The switch's ports the file had, and what the last sets it to: -1 for
    // one MAME wouldn't take (no value, or another default than the board's).
    int ports = 0;
    int had = -1;
    while (!r.atEnd()) {
        const QXmlStreamReader::TokenType token = r.readNext();
        if (r.hasError())
            return fresh();
        if (skipping > 0) {
            if (token == QXmlStreamReader::StartElement)
                ++skipping;
            else if (token == QXmlStreamReader::EndElement)
                --skipping;
            continue;
        }
        if (token == QXmlStreamReader::StartElement) {
            ++depth;
            const QXmlStreamAttributes a = r.attributes();
            if (depth == 2 && r.name() == QLatin1String("system") && a.value(QLatin1String("name")) == system)
                inSystem = true;
            else if (inSystem && depth == 3 && r.name() == QLatin1String("input"))
                inInput = true;
            else if (inInput && depth == 4 && r.name() == QLatin1String("port")
                     && a.value(QLatin1String("tag")) == dip.tag
                     && a.value(QLatin1String("type")) == QLatin1String("DIPSWITCH")
                     && a.value(QLatin1String("mask")).toInt() == dip.mask) {
                ++ports;
                had = a.hasAttribute(QLatin1String("value"))
                              && (a.value(QLatin1String("defvalue")).toInt() & dip.mask) == (dip.defaultValue & dip.mask)
                          ? a.value(QLatin1String("value")).toInt() & dip.mask : -1;
                --depth;
                skipping = 1;
                continue;
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (inInput && depth == 3) {
                port(w);
                written = true;
                inInput = false;
            } else if (inSystem && depth == 2) {
                if (!written) {
                    w.writeStartElement(QStringLiteral("input"));
                    port(w);
                    w.writeEndElement();
                    written = true;
                }
                inSystem = false;
            } else if (depth == 1 && !written) {
                w.writeStartElement(QStringLiteral("system"));
                w.writeAttribute(QStringLiteral("name"), system);
                w.writeStartElement(QStringLiteral("input"));
                port(w);
                w.writeEndElement();
                w.writeEndElement();
                written = true;
            }
            --depth;
        } else if (token == QXmlStreamReader::Characters && r.isWhitespace()) {
            // The writer lays the file out again.
            continue;
        }
        w.writeCurrentToken(r);
    }
    if (!written)
        return fresh();
    // The file as it is, to the byte, where it says so already: the
    // switch's one port with this value, or no port of it for the board's
    // own, which is how MAME keeps a switch left alone.
    if (ports == 1 ? had == wanted : (ports == 0 && atDefault))
        return cfg;
    return out;
}

QString screenShapeFor(const QString &setting, bool tube, const QSize &screen) {
    if (setting == QLatin1String("Square Pixels"))
        return QString();
    if (setting.isEmpty())
        return tube ? QStringLiteral("4:3") : QString();
    const bool hdFrame = !tube && screen.height() >= 720
                         && std::abs(double(screen.width()) / screen.height() - 16.0 / 9) < 0.02;
    if (setting == QLatin1String("4:3") && hdFrame)
        return QString();
    return setting;
}

QString videoOption(const QString &setting, bool windows) {
    if (setting == QLatin1String("OpenGL"))
        return QStringLiteral("opengl");
    if (setting == QLatin1String("BGFX"))
        return QStringLiteral("bgfx");
    if (setting == QLatin1String("Accelerated"))
        return windows ? QStringLiteral("d3d") : QStringLiteral("accel");
    if (setting == QLatin1String("Software"))
        return windows ? QStringLiteral("gdi") : QStringLiteral("soft");
    return QString();
}

QStringList screenArguments(const Machine &machine, int screenLines, const QString &shape, bool integer, bool fill,
                            const QString &monitor) {
    QStringList args;
    const bool turned = isTurned(monitor);
    if (turned)
        args << (monitor == kTurnedRight ? QStringLiteral("-rol") : QStringLiteral("-ror"));
    if (fill)
        return args << QStringLiteral("-nokeepaspect");
    if (!shape.isEmpty())
        args << QStringLiteral("-aspect") << shape;
    // The lines the picture has on the screen: a vertical game's are its
    // width before the rotation, on a monitor turned on its side a
    // horizontal game's.
    const bool vertical = machine.rotate == 90 || machine.rotate == 270;
    const int lines = vertical != turned ? machine.width : machine.height;
    if (integer && lines > 0 && lines <= screenLines)
        args << QStringLiteral("-nounevenstretch") << QStringLiteral("-unevenstretchx");
    return args;
}

QString stampOf(const QFileInfo &file) {
    if (!file.exists())
        return QString();
    return QStringLiteral("%1:%2").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
}

bool isShortName(const QString &name) {
    // By hand rather than a regular expression: it is asked of every set in
    // the folder, tens of thousands in a full set.
    if (name.isEmpty() || name.size() > 40)
        return false;
    for (const QChar c : name) {
        const char16_t u = c.unicode();
        if (!((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') || u == '_'))
            return false;
    }
    return true;
}

QString makerOf(const QString &manufacturer) {
    // A full set names a few thousand makers over tens of thousands of
    // games: each worked out once, on the thread asking.
    thread_local QHash<QString, QString> known;
    const auto found = known.constFind(manufacturer);
    if (found != known.constEnd())
        return *found;
    QString maker = manufacturer.trimmed();
    // "Namco (Midway license)": the maker, without whom it was made for.
    const int paren = maker.indexOf(QLatin1String(" ("));
    if (paren > 0)
        maker.truncate(paren);
    // "Capcom / Mitchell": the first of those who made it together.
    const int slash = maker.indexOf(QLatin1Char('/'));
    if (slash > 0)
        maker.truncate(slash);
    maker = maker.trimmed();
    // MAME's "<unknown>", and the odd game's "unknown".
    const QString company = maker.startsWith(QLatin1Char('<'))
                            || maker.compare(QLatin1String("unknown"), Qt::CaseInsensitive) == 0
                            ? QString() : companyOf(maker);
    known.insert(manufacturer, company);
    return company;
}

QString decadeOf(const QString &year) {
    // "1981", "198?", and "1982?" where MAME isn't sure of the year.
    // By hand, as isShortName() is: asked of every game.
    const QString text = year.trimmed();
    const auto digit = [&text](qsizetype i) { return text.at(i) >= QLatin1Char('0') && text.at(i) <= QLatin1Char('9'); };
    if (text.size() < 4 || text.size() > 5 || !digit(0) || !digit(1) || !digit(2)
        || !(digit(3) || text.at(3) == QLatin1Char('?')) || (text.size() == 5 && text.at(4) != QLatin1Char('?')))
        return QString();
    return text.left(3) + QStringLiteral("0s");
}

QString titleOf(const QString &description) {
    QString title = description;
    // "Galaga (Namco rev. B)": the game, without which version of it.
    const int paren = title.indexOf(QLatin1String(" ("));
    if (paren > 0)
        title.truncate(paren);
    // "Truxton / Tatsujin": the first of the names it went by.
    const int slash = title.indexOf(QLatin1String(" / "));
    if (slash > 0)
        title.truncate(slash);
    title = title.trimmed();
    return title.isEmpty() ? description.trimmed() : title;
}

bool isBootlegOrHack(const Machine &machine) {
    // The words whole, in either case: not Hackney's or a hacker's game.
    static const QRegularExpression word(QStringLiteral("\\b(bootlegs?|hacks?|hacked)\\b"),
                                         QRegularExpression::CaseInsensitiveOption);
    if (word.match(machine.manufacturer).hasMatch())
        return true;
    // Only what tells the set apart, in parentheses: a game named after one
    // is its maker's own.
    static const QRegularExpression inParentheses(QStringLiteral("\\(([^)]*)\\)"));
    auto parts = inParentheses.globalMatch(machine.description);
    while (parts.hasNext()) {
        if (word.match(parts.next().captured(1)).hasMatch())
            return true;
    }
    return false;
}

const QList<Region> &regions() {
    // Each region's words as MAME's arcade sets write them, "|" between;
    // Others', the regions the others don't name.
    static const QList<Region> kRegions = [] {
        const char *const kTable[][3] = {
            { "world", "World", "World|Export" },
            { "usa", "USA", "USA|US|North America|Canada" },
            { "europe", "Europe", "Europe|Euro|UK|Germany|France|Italy|Spain|Portugal|Holland|Netherlands|Belgium|"
                                  "Austria|Switzerland|Sweden|Norway|Denmark|Finland|Greece|Poland|Hungary|Czech|Russia" },
            { "asia", "Asia", "Asia" },
            { "japan", "Japan", "Japan" },
            { "korea", "Korea", "Korea" },
            { "china", "China", "China" },
            { "hong_kong", "Hong Kong", "Hong Kong" },
            { "taiwan", "Taiwan", "Taiwan" },
            { "hispanic", "Hispanic", "Hispanic|Latin America|Mexico|Argentina" },
            { "brazil", "Brazil", "Brazil" },
            { "oceania", "Oceania", "Oceania|Australia|New Zealand" },
            { "others", "Others", "Israel|Middle East" },
        };
        QList<Region> list;
        for (const auto &row : kTable)
            list << Region{ QLatin1String(row[0]), QLatin1String(row[1]), QString::fromLatin1(row[2]).split(QLatin1Char('|')) };
        return list;
    }();
    return kRegions;
}

QStringList regionsOf(const QString &description) {
    // Any region's word, whole: not the US of USA, nor the Euro of European.
    struct Words { QHash<QString, int> region; QRegularExpression any; };
    static const Words words = [] {
        Words all;
        QStringList pattern;
        for (int i = 0; i < regions().size(); ++i) {
            for (const QString &word : regions().at(i).words) {
                all.region.insert(word, i);
                pattern << QRegularExpression::escape(word);
            }
        }
        all.any.setPattern(QStringLiteral("\\b(?:%1)\\b").arg(pattern.join(QLatin1Char('|'))));
        return all;
    }();
    // Only what tells the set apart, in parentheses, as isBootlegOrHack()
    // reads it.
    static const QRegularExpression inParentheses(QStringLiteral("\\(([^)]*)\\)"));
    QList<bool> given(regions().size(), false);
    auto parts = inParentheses.globalMatch(description);
    while (parts.hasNext()) {
        auto found = words.any.globalMatch(parts.next().captured(1));
        while (found.hasNext())
            given[words.region.value(found.next().captured(0))] = true;
    }
    QStringList ids;
    for (int i = 0; i < given.size(); ++i) {
        if (given.at(i))
            ids << regions().at(i).id;
    }
    return ids;
}

QString systemOf(const QString &sourceFile) {
    // The boards most of MAME's games are on, as their makers named them.
    static const QHash<QString, QString> kBoards = {
        // Capcom, and Sony's ZN boards (Capcom's, Taito's and others')
        { QStringLiteral("cps1"), QStringLiteral("CPS-1") },
        { QStringLiteral("cps2"), QStringLiteral("CPS-2") },
        { QStringLiteral("cps3"), QStringLiteral("CPS-3") },
        { QStringLiteral("zn"), QStringLiteral("ZN") },
        // SNK
        { QStringLiteral("neogeo"), QStringLiteral("Neo-Geo") },
        { QStringLiteral("hng64"), QStringLiteral("Hyper Neo-Geo 64") },
        // Sega
        { QStringLiteral("naomi"), QStringLiteral("NAOMI") },
        { QStringLiteral("dc_atomiswave"), QStringLiteral("Atomiswave") },
        { QStringLiteral("segasp"), QStringLiteral("Sega SP") },
        { QStringLiteral("chihiro"), QStringLiteral("Chihiro") },
        { QStringLiteral("triforce"), QStringLiteral("Triforce") },
        { QStringLiteral("lindbergh"), QStringLiteral("Lindbergh") },
        { QStringLiteral("stv"), QStringLiteral("ST-V") },
        { QStringLiteral("model1"), QStringLiteral("Model 1") },
        { QStringLiteral("model2"), QStringLiteral("Model 2") },
        { QStringLiteral("model3"), QStringLiteral("Model 3") },
        { QStringLiteral("system1"), QStringLiteral("Sega System 1") },
        { QStringLiteral("system16"), QStringLiteral("Sega System 16") },
        { QStringLiteral("segas16a"), QStringLiteral("Sega System 16A") },
        { QStringLiteral("segas16b"), QStringLiteral("Sega System 16B") },
        { QStringLiteral("segas18"), QStringLiteral("Sega System 18") },
        { QStringLiteral("segas24"), QStringLiteral("Sega System 24") },
        { QStringLiteral("segas32"), QStringLiteral("Sega System 32") },
        { QStringLiteral("segac2"), QStringLiteral("Sega System C-2") },
        { QStringLiteral("segae"), QStringLiteral("Sega System E") },
        { QStringLiteral("segaxbd"), QStringLiteral("Sega X Board") },
        { QStringLiteral("segaybd"), QStringLiteral("Sega Y Board") },
        { QStringLiteral("segaorun"), QStringLiteral("Sega Out Run") },
        { QStringLiteral("segahang"), QStringLiteral("Sega Hang-On") },
        { QStringLiteral("megatech"), QStringLiteral("Mega-Tech") },
        { QStringLiteral("megaplay"), QStringLiteral("Mega Play") },
        // Namco
        { QStringLiteral("namcos1"), QStringLiteral("Namco System 1") },
        { QStringLiteral("namcos2"), QStringLiteral("Namco System 2") },
        { QStringLiteral("namcos10"), QStringLiteral("Namco System 10") },
        { QStringLiteral("namcos11"), QStringLiteral("Namco System 11") },
        { QStringLiteral("namcos12"), QStringLiteral("Namco System 12") },
        { QStringLiteral("namcos21"), QStringLiteral("Namco System 21") },
        { QStringLiteral("namcos22"), QStringLiteral("Namco System 22") },
        { QStringLiteral("namcos23"), QStringLiteral("Namco System 23") },
        { QStringLiteral("namcos86"), QStringLiteral("Namco System 86") },
        { QStringLiteral("namconb1"), QStringLiteral("Namco NB-1") },
        { QStringLiteral("namcona1"), QStringLiteral("Namco NA-1") },
        { QStringLiteral("namcops2"), QStringLiteral("Namco System 246") },
        // Konami
        { QStringLiteral("konamigx"), QStringLiteral("Konami GX") },
        { QStringLiteral("ksys573"), QStringLiteral("Konami System 573") },
        { QStringLiteral("djmain"), QStringLiteral("DJ Main") },
        { QStringLiteral("firebeat"), QStringLiteral("Firebeat") },
        { QStringLiteral("viper"), QStringLiteral("Konami Viper") },
        { QStringLiteral("twinkle"), QStringLiteral("Twinkle") },
        { QStringLiteral("hornet"), QStringLiteral("Konami Hornet") },
        { QStringLiteral("kpython2"), QStringLiteral("Konami Python 2") },
        // Taito
        { QStringLiteral("taito_b"), QStringLiteral("Taito B System") },
        { QStringLiteral("taito_f2"), QStringLiteral("Taito F2 System") },
        { QStringLiteral("taito_f3"), QStringLiteral("Taito F3 System") },
        { QStringLiteral("taito_h"), QStringLiteral("Taito H System") },
        { QStringLiteral("taito_l"), QStringLiteral("Taito L System") },
        { QStringLiteral("taito_x"), QStringLiteral("Taito X System") },
        { QStringLiteral("taito_z"), QStringLiteral("Taito Z System") },
        { QStringLiteral("taitojc"), QStringLiteral("Taito JC System") },
        { QStringLiteral("taitogn"), QStringLiteral("Taito G-NET") },
        { QStringLiteral("taitotz"), QStringLiteral("Taito Type-Zero") },
        { QStringLiteral("taitotx"), QStringLiteral("Taito Type X") },
        // Irem
        { QStringLiteral("m62"), QStringLiteral("Irem M62") },
        { QStringLiteral("m72"), QStringLiteral("Irem M72") },
        { QStringLiteral("m90"), QStringLiteral("Irem M90") },
        { QStringLiteral("m92"), QStringLiteral("Irem M92") },
        { QStringLiteral("m107"), QStringLiteral("Irem M107") },
        // Midway and Atari
        { QStringLiteral("midtunit"), QStringLiteral("Midway T-Unit") },
        { QStringLiteral("midwunit"), QStringLiteral("Midway Wolf Unit") },
        { QStringLiteral("midyunit"), QStringLiteral("Midway Y-Unit") },
        { QStringLiteral("midxunit"), QStringLiteral("Midway X-Unit") },
        { QStringLiteral("midvunit"), QStringLiteral("Midway V-Unit") },
        { QStringLiteral("mcr"), QStringLiteral("Midway MCR") },
        { QStringLiteral("mcr3"), QStringLiteral("Midway MCR-III") },
        { QStringLiteral("mcr68"), QStringLiteral("Midway MCR-68k") },
        { QStringLiteral("seattle"), QStringLiteral("Midway Seattle") },
        { QStringLiteral("vegas"), QStringLiteral("Midway Vegas") },
        { QStringLiteral("atarisy1"), QStringLiteral("Atari System 1") },
        { QStringLiteral("atarisy2"), QStringLiteral("Atari System 2") },
        { QStringLiteral("atarig1"), QStringLiteral("Atari G1") },
        { QStringLiteral("atarig42"), QStringLiteral("Atari G42") },
        { QStringLiteral("atarigt"), QStringLiteral("Atari GT") },
        { QStringLiteral("atarigx2"), QStringLiteral("Atari GX2") },
        // Nintendo
        { QStringLiteral("playch10"), QStringLiteral("PlayChoice-10") },
        { QStringLiteral("vsnes"), QStringLiteral("Vs. System") },
        { QStringLiteral("nss"), QStringLiteral("Super System") },
        // The rest
        { QStringLiteral("toaplan1"), QStringLiteral("Toaplan 1") },
        { QStringLiteral("toaplan2"), QStringLiteral("Toaplan 2") },
        { QStringLiteral("cave"), QStringLiteral("Cave 68000") },
        { QStringLiteral("cv1k"), QStringLiteral("Cave CV1000") },
        { QStringLiteral("psikyo"), QStringLiteral("Psikyo") },
        { QStringLiteral("psikyosh"), QStringLiteral("Psikyo SH-2") },
        { QStringLiteral("psikyo4"), QStringLiteral("Psikyo PS4") },
        { QStringLiteral("pgm"), QStringLiteral("PGM") },
        { QStringLiteral("pgm2"), QStringLiteral("PGM2") },
        { QStringLiteral("kaneko16"), QStringLiteral("Kaneko 16") },
        { QStringLiteral("suprnova"), QStringLiteral("Super Kaneko Nova") },
        { QStringLiteral("megasys1"), QStringLiteral("Mega System 1") },
        { QStringLiteral("ms32"), QStringLiteral("Mega System 32") },
        { QStringLiteral("seta"), QStringLiteral("Seta") },
        { QStringLiteral("seta2"), QStringLiteral("Seta 2") },
        { QStringLiteral("ssv"), QStringLiteral("Seta SSV") },
        { QStringLiteral("decocass"), QStringLiteral("DECO Cassette") },
        { QStringLiteral("deco32"), QStringLiteral("DECO 32") },
        { QStringLiteral("nmk16"), QStringLiteral("NMK16") },
    };
    // "capcom/cps1.cpp", or "cps1.cpp" from a MAME before its drivers went
    // in folders by maker: "cps1".
    const QString driver = sourceFile.section(QLatin1Char('/'), -1).section(QLatin1Char('.'), 0, 0).toLower();
    if (driver.isEmpty())
        return QString();
    return kBoards.value(driver, driver.toUpper());
}

QString genreOf(const QString &category) {
    QString text = category;
    text.remove(QLatin1String("* Mature *"));
    // A game of logic chips rather than a CPU's program (TTL * Driving /
    // Race) is of its kind all the same.
    const QLatin1String ttl("TTL *");
    if (text.startsWith(ttl))
        text.remove(0, ttl.size());
    const int slash = text.indexOf(QLatin1Char('/'));
    const QString main = (slash < 0 ? text : text.left(slash)).trimmed();
    const QString kind = slash < 0 ? QString() : text.mid(slash + 1).trimmed();
    if (main == QLatin1String("Fighter")) {
        // One against one, but the brawls through a level: Final Fight, Kung-Fu
        // Master, Double Dragon.
        static const QStringList brawls = { QStringLiteral("2.5D"), QStringLiteral("2D"), QStringLiteral("Vertical"),
                                            QStringLiteral("Field"), QStringLiteral("Scrolling") };
        return brawls.contains(kind) ? QStringLiteral("Beat 'em Up") : QStringLiteral("Fighting");
    }
    if (main == QLatin1String("Platform")) {
        if (kind.startsWith(QLatin1String("Shooter")))
            return QStringLiteral("Run and Gun");
        return kind == QLatin1String("Fighter") ? QStringLiteral("Beat 'em Up") : QStringLiteral("Platform");
    }
    if (main == QLatin1String("Shooter")) {
        // Flying ones, and the fixed ones under a field of enemies (Galaga).
        if (kind.startsWith(QLatin1String("Flying")) || kind == QLatin1String("Gallery")
                || kind == QLatin1String("Misc. Vertical") || kind == QLatin1String("Misc. Horizontal"))
            return QStringLiteral("Shmup");
        if (kind == QLatin1String("Walking"))
            return QStringLiteral("Run and Gun");
        if (kind == QLatin1String("Gun"))
            return QStringLiteral("Light Gun");
        return QStringLiteral("Shooter");
    }
    if (main == QLatin1String("Driving"))
        return QStringLiteral("Racing");
    return main;
}

QHash<QString, QString> readGenres(const QString &path) {
    QHash<QString, QString> genres;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return genres;
    // [Category]'s lines only: the file has a section for the version each
    // game came in as well.
    bool categories = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(QLatin1Char('['))) {
            categories = line.compare(QLatin1String("[Category]"), Qt::CaseInsensitive) == 0;
            continue;
        }
        const int equals = line.indexOf(QLatin1Char('='));
        if (!categories || equals <= 0 || line.startsWith(QLatin1Char(';')))
            continue;
        const QString genre = genreOf(line.mid(equals + 1));
        if (!genre.isEmpty())
            genres.insert(line.left(equals).trimmed().toLower(), genre);
    }
    return genres;
}

QString coinScript(int coins) {
    // Timed by the game's own clock, which stands still while MAME shows a
    // warning first. MAME runs the script again at every reset of the game
    // (F3, a watchdog), keeping its globals: the credits go in once.
    return QStringLiteral(
               "-- Written by OSD/OS as the game starts: the credits bought on its\n"
               "-- Arcade screen, player 1's coin pressed once for each.\n"
               "if osdos_coins_run then return end\n"
               "osdos_coins_run = true\n"
               "local left = %1\n"
               "local nextAt, hold, gap = %2, %3, %4\n"
               "local coin = manager.machine.ioport:token_to_input_type(\"COIN1\")\n"
               "local field\n"
               "for _, port in pairs(manager.machine.ioport.ports) do\n"
               "  for _, f in pairs(port.fields) do\n"
               "    if f.type == coin then field = f end\n"
               "  end\n"
               "end\n"
               "if field and left > 0 then\n"
               "  local down = false\n"
               "  local pressing\n"
               "  pressing = emu.add_machine_frame_notifier(function()\n"
               "    local now = manager.machine.time:as_double()\n"
               "    if now < nextAt then return end\n"
               "    if down then\n"
               "      field:clear_value()\n"
               "      left = left - 1\n"
               "      if left <= 0 then pressing:unsubscribe() end\n"
               "      nextAt = now + gap\n"
               "    else\n"
               "      field:set_value(1)\n"
               "      nextAt = now + hold\n"
               "    end\n"
               "    down = not down\n"
               "  end)\n"
               "end\n")
        .arg(coins)
        .arg(kCoinDelayMs / 1000.0)
        .arg(kCoinHoldMs / 1000.0)
        .arg(kCoinGapMs / 1000.0);
}

QString statsScript(bool system) {
    // Only what MAME 0.276 and the newer MAMEs of Homebrew and the BSDs
    // (0.289) both have: emu.register_frame_done(), emu.osd_ticks() and
    // osd_ticks_per_second(), manager.machine.screens and a screen's
    // frame_number(), manager.machine.video.speed_percent and
    // manager.machine.render.ui_container's draw_text(). The frame-done
    // callbacks run after MAME's UI has drawn into that container, which it
    // empties at each frame, and before the frame goes to the screen. The
    // frame rate is the game's first screen's frames over the second (the
    // callbacks' own count where it has no screen). The files are read with
    // Lua's io, which MAME opens, the firmware's node looked for with the
    // lfs MAME preloads; a file that isn't there gives nil, and its part is
    // left out.
    QString script = QStringLiteral(
        "-- Written by OSD/OS as the game starts: Show Stats' line in the top\n"
        "-- left corner of the screen.\n"
        "if not osdos_stats_run then\n"
        "  osdos_stats_run = true\n");
    script += system ? QStringLiteral("  local system = true\n") : QStringLiteral("  local system = false\n");
    script += QString::fromUtf8(R"lua(  local perSecond = emu.osd_ticks_per_second()
  local since = emu.osd_ticks()
  local frames = 0
  local screen
  for _, first in pairs(manager.machine.screens) do
    screen = first
    break
  end
  local lastFrame = screen and screen:frame_number()
  local line = ""
  local busy, total
  local function firstLine(path)
    local file = io.open(path, "r")
    if not file then return nil end
    local text = file:read("*l")
    file:close()
    return text
  end
  -- The firmware's node: soc/soc:firmware on a Pi 4, under the soc's
  -- address on a Pi 5; looked for once, with MAME's lfs.
  local throttledPath, looked
  local function throttledFile()
    if looked then return throttledPath end
    looked = true
    local base = "/sys/devices/platform"
    if firstLine(base .. "/soc/soc:firmware/get_throttled") then
      throttledPath = base .. "/soc/soc:firmware/get_throttled"
      return throttledPath
    end
    local found, lfs = pcall(require, "lfs")
    if not found then return nil end
    pcall(function()
      for soc in lfs.dir(base) do
        if soc:match("^soc") then
          pcall(function()
            for node in lfs.dir(base .. "/" .. soc) do
              local path = base .. "/" .. soc .. "/" .. node .. "/get_throttled"
              if not throttledPath and node:match("^soc.*:firmware$") and firstLine(path) then
                throttledPath = path
              end
            end
          end)
        end
      end
    end)
    return throttledPath
  end
  local function machineState()
    local parts = {}
    local stat = firstLine("/proc/stat")
    if stat and stat:match("^cpu%s") then
      local fields, sum = {}, 0
      for value in stat:gmatch("%d+") do
        if #fields < 8 then
          fields[#fields + 1] = tonumber(value)
          sum = sum + fields[#fields]
        end
      end
      if #fields >= 4 then
        local work = sum - fields[4] - (fields[5] or 0)
        if total and sum > total then
          parts[#parts + 1] = string.format("CPU: %d%%", math.floor(100 * (work - busy) / (sum - total) + 0.5))
        end
        busy, total = work, sum
      end
    end
    for zone = 0, 9 do
      local milli = tonumber(firstLine("/sys/class/thermal/thermal_zone" .. zone .. "/temp") or "")
      if milli then
        parts[#parts + 1] = string.format("%dC", math.floor(milli / 1000 + 0.5))
        break
      end
    end
    local throttled = throttledFile() and firstLine(throttledPath)
    local flags = throttled and tonumber((throttled:gsub("^%s*0[xX]", "")), 16)
    if flags then
      if flags % 2 == 1 then parts[#parts + 1] = "UNDERVOLT" end
      if math.floor(flags / 2) % 8 ~= 0 then parts[#parts + 1] = "THROTTLED" end
    end
    return table.concat(parts, " | ")
  end
  emu.register_frame_done(function()
    frames = frames + 1
    local now = emu.osd_ticks()
    if now - since >= perSecond then
      if screen then
        local frame = screen:frame_number()
        frames, lastFrame = frame - lastFrame, frame
      end
      line = string.format("FPS: %6.2f | SPEED: %d%%", frames * perSecond / (now - since),
                           math.floor(manager.machine.video.speed_percent * 100 + 0.5))
      if system then
        local state = machineState()
        if state ~= "" then line = line .. " | " .. state end
      end
      frames, since = 0, now
    end
    if line ~= "" then
      manager.machine.render.ui_container:draw_text(0.05, 0.05, line, 0xffffffff, 0xc0000000)
    end
  end)
end
)lua");
    return script;
}

QString autobootScript(int coins, bool stats, bool system) {
    // Show Stats' part first: the credits' returns from the script at a
    // reset of the game.
    QString script;
    if (stats)
        script += statsScript(system);
    if (coins > 0)
        script += coinScript(coins);
    return script;
}

QString controllerConfig(const QStringList &playerDevices, const QList<QStringList> &arcade) {
    QString maps;
    QString ports;
    // A player's Coin and Start: their controller's Arcade Buttons', else
    // its own.
    const auto coinAndStart = [&playerDevices, &arcade](int p) {
        const QStringList inputs = arcade.value(p);
        const QString coin = inputs.value(controllers::kArcadeCoin);
        const QString start = inputs.value(controllers::kArcadeStart);
        const bool theirs = !playerDevices.value(p).trimmed().isEmpty() && !coin.isEmpty() && !start.isEmpty();
        return QStringLiteral(" OR JOYCODE_%1_%2 JOYCODE_%1_%3")
            .arg(p + 1)
            .arg(theirs ? coin : QStringLiteral("SELECT"), theirs ? start : QStringLiteral("START"));
    };
    // Coin and Start on every player's controller, as player 1's may be the
    // one unplugged; on MAME's first joystick always, player 1's when no
    // controller is set.
    QString leave = QStringLiteral("KEYCODE_ESC") + coinAndStart(0);
    QSet<QString> mapped;
    for (int p = 0; p < playerDevices.size(); ++p) {
        const QString device = playerDevices.at(p).trimmed();
        if (device.isEmpty())
            continue;
        if (p > 0)
            leave += coinAndStart(p);
        const QStringList inputs = arcade.value(p);
        for (int i = 0; i < inputs.size() && i < controllers::kArcadeInputs; ++i)
            ports += arcadePort(p, i, inputs.at(i));
        // MAME keeps one line per device: a second player on a pad of the
        // same model goes where MAME's order puts it.
        if (mapped.contains(device))
            continue;
        mapped.insert(device);
        maps += QStringLiteral("            <mapdevice device=\"%1\" controller=\"JOYCODE_%2\" />\n")
                    .arg(device.toHtmlEscaped()).arg(p + 1);
    }
    return QStringLiteral(
               "<?xml version=\"1.0\"?>\n"
               "<!-- Written by OSD/OS as each game starts: the players of Settings -> Controls, their\n"
               "     Arcade Buttons, and Coin and Start together on any player's controller, or Esc,\n"
               "     to leave the game. -->\n"
               "<mameconfig version=\"10\">\n"
               "    <system name=\"default\">\n"
               "        <input>\n"
               "%1"
               "%2"
               "            <port type=\"UI_CANCEL\">\n"
               "                <newseq type=\"standard\">%3</newseq>\n"
               "            </port>\n"
               "        </input>\n"
               "    </system>\n"
               "</mameconfig>\n")
        .arg(maps, ports, leave);
}

QStringList boundPorts(const QByteArray &cfg) {
    QStringList bound;
    QXmlStreamReader xml(cfg);
    QString port;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("port"))
            port = xml.attributes().value(QLatin1String("type")).toString();
        else if (xml.isEndElement() && xml.name() == QLatin1String("port"))
            port.clear();
        else if (xml.isStartElement() && xml.name() == QLatin1String("newseq") && !port.isEmpty() && !bound.contains(port))
            bound << port;
    }
    return bound;
}

QList<XInputSlot> xinputSlots() {
    QList<XInputSlot> xinput;
#ifdef Q_OS_WIN
    // XInputGetCapabilitiesEx, xinput1_4's 108th, which SDL uses too: the
    // capabilities, then the vendor, product and version.
    struct CapabilitiesEx {
        BYTE type;
        BYTE subType;
        WORD flags;
        WORD buttons;
        BYTE leftTrigger;
        BYTE rightTrigger;
        SHORT thumbs[4];
        WORD leftMotor;
        WORD rightMotor;
        WORD vendor;
        WORD product;
        WORD version;
        WORD unknown1;
        DWORD unknown2;
    };
    using GetCapabilitiesEx = DWORD(WINAPI *)(DWORD, DWORD, DWORD, CapabilitiesEx *);
    static const GetCapabilitiesEx get = [] {
        const HMODULE dll = LoadLibraryW(L"xinput1_4.dll");
        return dll ? reinterpret_cast<GetCapabilitiesEx>(GetProcAddress(dll, reinterpret_cast<LPCSTR>(108))) : nullptr;
    }();
    if (!get)
        return xinput;
    for (DWORD slot = 0; slot < 4; ++slot) {
        CapabilitiesEx caps{};
        if (get(1, slot, 0, &caps) == ERROR_SUCCESS && (caps.vendor || caps.product))
            xinput.append({ int(slot), caps.vendor, caps.product, caps.subType });
    }
#endif
    return xinput;
}

QList<PadDevice> padDevices(const QStringList &playerGuids, bool windows, const QList<XInputSlot> &xinput) {
    QList<PadDevice> devices(playerGuids.size());
    QSet<int> slotsTaken;
    for (int p = 0; p < playerGuids.size(); ++p) {
        const QString guid = playerGuids.at(p).trimmed().toLower();
        if (guid.isEmpty())
            continue;
        if (!windows) {
            // Its part every SDL gives alike, where it tells it from the
            // other players' pads; a pad of the same GUID is the same model.
            const QString part = controllers::guidDevicePart(guid);
            bool shared = false;
            for (int other = 0; other < playerGuids.size() && !part.isEmpty(); ++other) {
                const QString theirs = playerGuids.at(other).trimmed().toLower();
                if (other != p && theirs != guid && controllers::guidDevicePart(theirs) == part)
                    shared = true;
            }
            devices[p].id = part.isEmpty() || shared ? guid : part;
            continue;
        }
        // Where MAME's name for it can't be told: SDL's GUID, which no
        // device of winhybrid's matches, and MAME's order.
        devices[p].id = guid;
        devices[p].byOrder = true;
        quint16 vendor = 0, product = 0;
        if (!controllers::guidVendorProduct(guid, &vendor, &product))
            continue;   // a pad known by its name alone
        const auto slot = std::find_if(xinput.cbegin(), xinput.cend(), [&](const XInputSlot &s) {
            return s.vendor == vendor && s.product == product && !slotsTaken.contains(s.slot);
        });
        if (slot != xinput.cend()) {
            slotsTaken.insert(slot->slot);
            devices[p].id = QStringLiteral("XInput Player %1").arg(slot->slot + 1);
            devices[p].byOrder = false;
            devices[p].xinputArcade = slot->subtype == 0x03 || slot->subtype == 0x13;
            continue;
        }
        // XInput's own driver in SDL ('x'), with no slot found.
        if (guid.mid(28, 2) == QLatin1String("78"))
            continue;
        devices[p].byOrder = false;
        // DirectInput's product GUID: the product and vendor, then "PIDVID".
        devices[p].id = QStringLiteral("product_%1%2-0000-0000-0000-504944564944")
                            .arg(product, 4, 16, QLatin1Char('0'))
                            .arg(vendor, 4, 16, QLatin1Char('0'));
        devices[p].ownButtons = true;
    }
    return devices;
}

QStringList xinputArcadeInputs(const QStringList &inputs) {
    static const QHash<QString, QString> renumbered{
        { QStringLiteral("SLIDER1_NEG_SWITCH"), QStringLiteral("BUTTON5") },
        { QStringLiteral("SLIDER2_NEG_SWITCH"), QStringLiteral("BUTTON6") },
        { QStringLiteral("BUTTON5"), QStringLiteral("BUTTON7") },
        { QStringLiteral("BUTTON6"), QStringLiteral("BUTTON8") },
        { QStringLiteral("BUTTON7"), QStringLiteral("BUTTON9") },
        { QStringLiteral("BUTTON8"), QStringLiteral("BUTTON10") },
    };
    QStringList out;
    for (const QString &input : inputs)
        out << renumbered.value(input, input);
    return out;
}

Missing missingFiles(const QString &output) {
    // "pacman.6e NOT FOUND (tried in pacman puckman)": not an optional file,
    // nor one with no good dump known, which MAME goes on without.
    static const QRegularExpression notFound(
        QStringLiteral("^(\\S+) NOT FOUND(?: \\(tried in ([^)]*)\\))?\\s*$"));
    Missing missing;
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QRegularExpressionMatch m = notFound.match(line.trimmed());
        if (!m.hasMatch())
            continue;
        if (!missing.files.contains(m.captured(1)))
            missing.files << m.captured(1);
        const QStringList sets = m.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString &set : sets) {
            if (!missing.sets.contains(set))
                missing.sets << set;
        }
    }
    return missing;
}

QString lastError(const QString &output) {
    // MAME's own lines: not those of the libraries it uses, ALSA's above all,
    // which complain at every start on a system with no sound card.
    QStringList lines;
    const QStringList all = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : all) {
        const QString text = line.trimmed();
        if (!text.isEmpty() && !text.startsWith(QLatin1String("ALSA lib ")))
            lines << text;
    }
    // MAME ends on what stopped it: the last of its lines that says it is an
    // error, among the last few, else its last line.
    for (int i = lines.size() - 1; i >= 0 && i >= lines.size() - 5; --i) {
        if (lines.at(i).contains(QLatin1String("error"), Qt::CaseInsensitive))
            return lines.at(i);
    }
    return lines.isEmpty() ? QString() : lines.last();
}

} // namespace mame
