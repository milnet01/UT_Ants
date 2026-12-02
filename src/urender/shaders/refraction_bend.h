// How far see-through water bends what is behind it -- UTA-0273 SS 4.4.
//
// READ BY BOTH LANGUAGES: water.glsl bends by these, and urender/Refraction.h
// copies only as much of the frame as they can reach (UTA-0448). One file, so
// the two cannot disagree. Plain #defines, the one form GLSL and C++ share.
//
// First values, chosen by eye, not fitted: the original draws none of this.
// UTA-0273 SS 13 records how they were chosen. A full unit of the ripple's
// tilt moves what is behind by UTA_REFRACTION_PIXELS pixels of a 1080-line
// view, for water UTA_REFRACTION_REFERENCE_UNITS from the eye. Nearer water
// bends it further on screen, as the same bend spans more pixels.

#ifndef UTA_REFRACTION_BEND_H
#define UTA_REFRACTION_BEND_H

#define UTA_REFRACTION_PIXELS 64.0
#define UTA_REFRACTION_REFERENCE_UNITS 256.0

#endif
