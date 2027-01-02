#pragma once

#include <QLatin1Char>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <algorithm>

// Video Arguments (the app's mpv_video_args): the mpv options in it that say
// how a picture is decoded, scaled and put on the screen, and no others.
//
// The setting comes from anywhere a setting does, a link or a file of OSD/OS
// Setup's made by someone else too, and mpv has options that run a program,
// load a script or a whole config file, write a file or open an address
// (--script, --include=memory://…, --input-commands, --log-file,
// --vf=lavfi=[…]). So the options taken are named here rather than the ones
// that aren't: what mpv gains later is refused until it is looked at.
namespace videoargs {

// The option's name without its dashes, its "no-" and mpv's list suffixes.
inline QString nameOf(const QString &arg) {
    static const QRegularExpression shape(
        QRegularExpression::anchoredPattern(QStringLiteral("--(?:no-)?([a-z0-9][a-z0-9-]*?)(?:-(?:add|append|pre|set|clr))?(?:=.*)?")));
    const QRegularExpressionMatch match = shape.match(arg);
    return match.hasMatch() ? match.captured(1) : QString();
}

// --vf's filters, each by its name and mpv's own syntax (name=value:value),
// without brackets or quotes: FFmpeg's graph syntax (lavfi) has filters that
// read and write files.
inline bool picturesFilters(const QString &value) {
    static const QSet<QString> kFilters = {
        QStringLiteral("format"),    QStringLiteral("sub"),        QStringLiteral("gpu"),
        QStringLiteral("fingerprint"), QStringLiteral("vavpp"),    QStringLiteral("vdpaupp"),
        QStringLiteral("d3d11vpp"),  QStringLiteral("crop"),       QStringLiteral("scale"),
        QStringLiteral("pad"),       QStringLiteral("fps"),        QStringLiteral("hflip"),
        QStringLiteral("vflip"),     QStringLiteral("rotate"),     QStringLiteral("transpose"),
        QStringLiteral("eq"),        QStringLiteral("setsar"),     QStringLiteral("setdar"),
        QStringLiteral("setfield"),  QStringLiteral("yadif"),      QStringLiteral("bwdif"),
        QStringLiteral("w3fdif"),    QStringLiteral("estdif"),     QStringLiteral("field"),
        QStringLiteral("fieldorder"), QStringLiteral("interlace"), QStringLiteral("tinterlace"),
        QStringLiteral("separatefields"), QStringLiteral("weave"), QStringLiteral("hqdn3d"),
        QStringLiteral("unsharp"),   QStringLiteral("gradfun"),    QStringLiteral("deband"),
    };
    static const QRegularExpression plain(QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9_.:=,@/*()+!-]*")));
    static const QRegularExpression label(QStringLiteral("^@[A-Za-z0-9_-]+:"));
    if (!plain.match(value).hasMatch())
        return false;
    const QStringList filters = value.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (QString filter : filters) {
        filter.remove(label);
        if (filter.startsWith(QLatin1Char('!')))
            filter.remove(0, 1);
        if (!kFilters.contains(filter.section(QLatin1Char('='), 0, 0)))
            return false;
    }
    return true;
}

// Whether one word of the line is such an option.
inline bool taken(const QString &arg) {
    static const QSet<QString> kOptions = {
        // The output, the decoder, the screen.
        QStringLiteral("vo"), QStringLiteral("vd"), QStringLiteral("profile"), QStringLiteral("spirv-compiler"),
        QStringLiteral("cuda-decode-device"), QStringLiteral("vaapi-device"), QStringLiteral("fbo-format"),
        QStringLiteral("swapchain-depth"), QStringLiteral("framedrop"), QStringLiteral("untimed"),
        QStringLiteral("display-fps-override"), QStringLiteral("override-display-fps"), QStringLiteral("fps"),
        QStringLiteral("container-fps-override"), QStringLiteral("correct-pts"), QStringLiteral("mc"),
        QStringLiteral("autosync"), QStringLiteral("monitoraspect"), QStringLiteral("monitorpixelaspect"),
        QStringLiteral("keepaspect"), QStringLiteral("keepaspect-window"), QStringLiteral("panscan"),
        QStringLiteral("fs"), QStringLiteral("fullscreen"), QStringLiteral("native-fs"), QStringLiteral("screen"),
        QStringLiteral("screen-name"), QStringLiteral("fs-screen"), QStringLiteral("fs-screen-name"),
        QStringLiteral("geometry"), QStringLiteral("autofit"), QStringLiteral("autofit-larger"),
        QStringLiteral("autofit-smaller"), QStringLiteral("border"), QStringLiteral("ontop"),
        QStringLiteral("hidpi-window-scale"), QStringLiteral("force-window"),
        // The picture: its scaling, colours and fields.
        QStringLiteral("vf"), QStringLiteral("deinterlace"), QStringLiteral("deinterlace-field-parity"),
        QStringLiteral("background"), QStringLiteral("background-color"), QStringLiteral("alpha"),
        QStringLiteral("brightness"), QStringLiteral("contrast"), QStringLiteral("saturation"), QStringLiteral("hue"),
        QStringLiteral("gamma"), QStringLiteral("gamma-factor"), QStringLiteral("gamma-auto"), QStringLiteral("sharpen"),
        QStringLiteral("correct-downscaling"), QStringLiteral("linear-downscaling"), QStringLiteral("linear-upscaling"),
        QStringLiteral("scaler-lut-size"), QStringLiteral("scaler-resizes-only"), QStringLiteral("error-diffusion"),
        QStringLiteral("temporal-dither"), QStringLiteral("temporal-dither-period"), QStringLiteral("blend-subtitles"),
        QStringLiteral("allow-delayed-peak-detect"), QStringLiteral("inverse-tone-mapping"),
        QStringLiteral("glsl-shader"), QStringLiteral("glsl-shaders"), QStringLiteral("glsl-shader-opts"),
        QStringLiteral("icc-profile"), QStringLiteral("icc-profile-auto"), QStringLiteral("icc-intent"),
    };
    // Families of them, by how their names begin.
    static const QStringList kFamilies = {
        QStringLiteral("hwdec"),    QStringLiteral("gpu-"),     QStringLiteral("drm-"),      QStringLiteral("opengl-"),
        QStringLiteral("vulkan-"),  QStringLiteral("egl-"),     QStringLiteral("angle-"),    QStringLiteral("d3d11"),
        QStringLiteral("wayland-"), QStringLiteral("x11-"),     QStringLiteral("macos-"),    QStringLiteral("cocoa-"),
        QStringLiteral("vo-vaapi-"), QStringLiteral("vo-vdpau-"), QStringLiteral("video-"),  QStringLiteral("vd-"),
        QStringLiteral("sws-"),     QStringLiteral("zimg-"),    QStringLiteral("scale"),     QStringLiteral("cscale"),
        QStringLiteral("dscale"),   QStringLiteral("tscale"),   QStringLiteral("deband"),    QStringLiteral("dither"),
        QStringLiteral("sigmoid-"), QStringLiteral("target-"),  QStringLiteral("tone-mapping"), QStringLiteral("gamut-"),
        QStringLiteral("hdr-"),     QStringLiteral("interpolation"),
    };
    const QString name = nameOf(arg);
    if (name.isEmpty())
        return false;
    const qsizetype equals = arg.indexOf(QLatin1Char('='));
    const QString value = equals < 0 ? QString() : arg.mid(equals + 1);
    // No address, whatever the option (memory:// holds a file in itself), and
    // no folder to write a cache in.
    if (value.contains(QLatin1String("://")) || name.endsWith(QLatin1String("-dir")))
        return false;
    if (name == QLatin1String("vf"))
        return picturesFilters(value);
    // The output that writes each frame to a file.
    if (name == QLatin1String("vo") && value.contains(QLatin1String("image")))
        return false;
    return kOptions.contains(name) || std::any_of(kFamilies.cbegin(), kFamilies.cend(), [&name](const QString &family) {
        return name.startsWith(family);
    });
}

// The line's words, split at its spaces as they are handed to mpv: those
// taken, and into refused, where given, those left out.
inline QStringList of(const QString &line, QStringList *refused = nullptr) {
    QStringList args;
    const QStringList words = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &word : words) {
        if (taken(word))
            args << word;
        else if (refused)
            *refused << word;
    }
    return args;
}

} // namespace videoargs
