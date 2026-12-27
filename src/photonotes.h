#pragma once

#include <QByteArray>

/// What a JPG or PNG says about itself besides the picture: which way up, and its colors.
struct PhotoNotes {
    int orientation = 1;
    QByteArray colorProfile;

    /// Notes that are missing or damaged count as an upright sRGB photo.
    static PhotoNotes read(const QByteArray &file);
};
