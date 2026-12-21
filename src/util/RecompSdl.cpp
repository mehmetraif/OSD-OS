#include "RecompSdl.h"

#include <QDir>
#include <QFileInfo>
#include <QLatin1Char>
#include <QLatin1String>

namespace recompsdl {

QList<QPair<QString, QString>> consoleEnvironment(const QString &libraryFolder,
                                                  const QProcessEnvironment &environment)
{
    QList<QPair<QString, QString>> entries;
#ifdef Q_OS_LINUX
    // A desktop's session: the game's own SDL draws in a window there.
    if (!environment.value(QStringLiteral("WAYLAND_DISPLAY")).isEmpty()
        || !environment.value(QStringLiteral("DISPLAY")).isEmpty())
        return entries;
    if (libraryFolder.isEmpty())
        return entries;
    const QFileInfo library(QDir(libraryFolder).filePath(QLatin1String(kLibraryFile)));
    if (!library.isFile() || !library.isReadable())
        return entries;
    // By the path the system finds it at, as SDL's dlopen() will (a folder
    // given through the app's bin/.., or a link, resolved).
    const QString path = library.canonicalFilePath();
    if (path.isEmpty() || path.contains(QLatin1Char(',')))
        return entries;
    if (environment.value(QStringLiteral("SDL3_DYNAMIC_API")).isEmpty())
        entries << qMakePair(QStringLiteral("SDL3_DYNAMIC_API"), path);
    if (environment.value(QStringLiteral("SDL_VIDEO_DRIVER")).isEmpty())
        entries << qMakePair(QStringLiteral("SDL_VIDEO_DRIVER"), QStringLiteral("kmsdrm"));
#else
    Q_UNUSED(libraryFolder);
    Q_UNUSED(environment);
#endif
    return entries;
}

QStringList vulkanDriverFolders() {
    return { QStringLiteral("/etc/vulkan/icd.d"), QStringLiteral("/usr/local/share/vulkan/icd.d"),
             QStringLiteral("/usr/share/vulkan/icd.d") };
}

QList<QPair<QString, QString>> vulkanDriverEnvironment(const QString &stem, const QStringList &folders,
                                                       const QProcessEnvironment &environment)
{
    QList<QPair<QString, QString>> entries;
    if (stem.isEmpty() || !environment.value(QStringLiteral("VK_DRIVER_FILES")).isEmpty()
        || !environment.value(QStringLiteral("VK_ICD_FILENAMES")).isEmpty())
        return entries;
    QStringList names;
    QStringList files;
    for (const QString &folder : folders) {
        const QFileInfoList found = QDir(folder).entryInfoList({ stem + QStringLiteral("_icd*.json") },
                                                               QDir::Files | QDir::Readable, QDir::Name);
        for (const QFileInfo &manifest : found) {
            // (a ':' in the path would split it)
            if (names.contains(manifest.fileName()) || manifest.absoluteFilePath().contains(QLatin1Char(':')))
                continue;
            names << manifest.fileName();
            files << manifest.absoluteFilePath();
        }
    }
    if (files.isEmpty())
        return entries;
    const QString list = files.join(QLatin1Char(':'));
    entries << qMakePair(QStringLiteral("VK_DRIVER_FILES"), list)
            << qMakePair(QStringLiteral("VK_ICD_FILENAMES"), list);
    return entries;
}

QStringList padDriverHints() {
    // SDL 3.4's names for them (SDL_hints.h); the Steam Controller's hint
    // turns its Triton driver off too.
    return { QStringLiteral("SDL_JOYSTICK_HIDAPI_8BITDO"),     QStringLiteral("SDL_JOYSTICK_HIDAPI_FLYDIGI"),
             QStringLiteral("SDL_JOYSTICK_HIDAPI_GIP"),        QStringLiteral("SDL_JOYSTICK_HIDAPI_LG4FF"),
             QStringLiteral("SDL_JOYSTICK_HIDAPI_SINPUT"),     QStringLiteral("SDL_JOYSTICK_HIDAPI_STEAM"),
             QStringLiteral("SDL_JOYSTICK_HIDAPI_STEAM_HORI"), QStringLiteral("SDL_JOYSTICK_HIDAPI_SWITCH2"),
             QStringLiteral("SDL_JOYSTICK_HIDAPI_ZUIKI") };
}

QList<QPair<QString, QString>> padDriverEnvironment(const QProcessEnvironment &environment) {
    QList<QPair<QString, QString>> entries;
    for (const QString &hint : padDriverHints()) {
        if (environment.value(hint).isEmpty())
            entries << qMakePair(hint, QStringLiteral("0"));
    }
    return entries;
}

} // namespace recompsdl
