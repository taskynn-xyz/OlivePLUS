#ifndef STYLING_H
#define STYLING_H

#include <QColor>
#include <QPalette>
#include <QString>
#include <QVector>

namespace olive {
  namespace styling {

    /**
     * @brief Officially supported styles to use in Olive
     *
     * Values are saved to the config file as integers, so only append new entries.
     */
    enum Style {
      /** Slate dark - the default OlivePLUS look */
      kOliveDefaultDark = 0,

      /** Soft light */
      kOliveDefaultLight = 1,

      /** Native OS styling with dark icons */
      kNativeDarkIcons = 2,

      /** Native OS styling with light icons */
      kNativeLightIcons = 3,

      /** Deep blue-black dark theme */
      kOliveMidnight = 4,

      /** Cool blue-grey dark theme */
      kOliveNord = 5,

      /** Warm paper light theme */
      kOlivePaper = 6,

      /** Forest green dark theme */
      kOliveForest = 7,

      /** Ocean teal dark theme */
      kOliveOcean = 8,

      /** Dusk violet dark theme */
      kOliveDusk = 9,

      /** Ember warm dark theme */
      kOliveEmber = 10,

      /** Wine burgundy dark theme */
      kOliveWine = 11,

      /** Graphite neutral dark theme */
      kOliveGraphite = 12,

      /** Cobalt blue dark theme */
      kOliveCobalt = 13,

      /** Solarized dark theme */
      kOliveSolarizedDark = 14,

      /** Solarized light theme */
      kOliveSolarizedLight = 15,

      /** Gruvbox dark theme */
      kOliveGruvboxDark = 16,

      /** Gruvbox light theme */
      kOliveGruvboxLight = 17,

      /** Dracula dark theme */
      kOliveDracula = 18,

      /** Tokyo Night dark theme */
      kOliveTokyoNight = 19,

      /** Monokai dark theme */
      kOliveMonokai = 20,

      /** Catppuccin Mocha dark theme */
      kOliveCatppuccinMocha = 21,

      /** Catppuccin Latte light theme */
      kOliveCatppuccinLatte = 22,

      /** Rose Pine dark theme */
      kOliveRosePine = 23,

      /** Sand warm light theme */
      kOliveSand = 24,

      /** Mint fresh light theme */
      kOliveMint = 25,

      /** Lavender soft light theme */
      kOliveLavender = 26
    };

    /**
     * @brief Colour set for one theme
     *
     * Every colour used by the interface comes from here, so widgets that paint
     * themselves (timeline, effect headers, collapsible sections) follow the theme too.
     */
    struct Theme {
      Style style;
      QString name;
      bool dark;

      QColor window;        // main background
      QColor surface;       // panels, headers, menus
      QColor field;         // inputs, lists
      QColor border;        // outlines and separators
      QColor hover;         // hover fill
      QColor pressed;       // pressed fill
      QColor text;
      QColor disabled_text;
      QColor accent;
      QColor accent_solid;
      QColor accent_text;
      QColor selection;
      QColor selection_text;
    };

    /**
     * @brief Return whether to use dark icons or light icons
     */
    bool UseDarkIcons();

    /**
     * @brief Return whether to use native UI or Fusion
     */
    bool UseNativeUI();

    /**
     * @brief Return the current icon color based on Config::use_dark_icons.
     */
    QColor GetIconColor();

    /**
     * @brief Get the theme colours for a style
     */
    Theme GetTheme(Style style);

    /**
     * @brief All built-in colorways in display order
     *
     * Native OS styles are not included here because they do not use theme colors.
     */
    QVector<Style> ColorwayStyles();

    /**
     * @brief Get the theme colours for the current application style
     */
    Theme CurrentTheme();

    /**
     * @brief Palette matching a theme
     */
    QPalette GetPalette(const Theme& theme);

    /**
     * @brief Minimal, easy-on-the-eyes stylesheet for a theme
     */
    QString GetStyleSheet(const Theme& theme);

    /**
     * @brief Compatibility helper: stylesheet for the classic dark/light pair
     */
    QString GetFluentStyleSheet(bool dark);
  }
}

#endif // STYLING_H
