# Everything but main.cpp, shared by the app and the test binary. Sources,
# QML and shaders are picked up by name, so adding a file needs no edit here.
INCLUDEPATH += $$PWD

# The effect catalog is written as aggregates that leave trailing members at
# their defaults on purpose.
QMAKE_CXXFLAGS_WARN_ON += -Wno-missing-field-initializers

# The desktop portal file chooser is a Linux thing; macOS and Windows use
# Qt Quick's native dialogs.
linux:!android {
    QT += dbus
    DEFINES += PREMIERCRO_PORTAL
}

HEADERS += $$files($$PWD/*.h)
ALL_SOURCES = $$files($$PWD/*.cpp)
for (file, ALL_SOURCES): !equals(file, $$PWD/main.cpp): SOURCES += $$file

# Shaders are compiled to .qsb (SPIR-V plus GLSL, HLSL and MSL) by qsb from
# Qt Shader Tools each time qmake runs, which bin/build does on every build.
QSB = $$[QT_HOST_LIBEXECS]/qsb
!exists($$QSB): QSB = $$[QT_INSTALL_BINS]/qsb
GLSL_TARGETS = "100 es,120,150"
SHADER_OUT = $$OUT_PWD/shaders
mkpath($$SHADER_OUT)
SHADERS = $$files($$PWD/shaders/*.vert) $$files($$PWD/shaders/*.frag)
for (shader, SHADERS) {
    name = $$basename(shader)
    !system($$QSB --glsl $$shell_quote($$GLSL_TARGETS) --hlsl 50 --msl 12 -o $$shell_quote($$SHADER_OUT/$${name}.qsb) $$shell_quote($$shader)): error("qsb failed on $$shader")
}

# One resource file for QML, shaders and assets, written fresh by qmake.
# qmldir is generated too: Style and Ui are singletons, every other .qml
# file in qml/ is a component.
QML_FILES = $$files($$PWD/qml/*.qml)
QMLDIR_LINES = "singleton Style 1.0 Style.qml" "singleton Ui 1.0 Ui.qml"
for (file, QML_FILES) {
    component = $$basename(file)
    component ~= s/\\.qml$//
    !contains(component, ^(Style|Ui|Main)$): QMLDIR_LINES += "$$component 1.0 $$basename(file)"
}
write_file($$OUT_PWD/qmldir, QMLDIR_LINES)

RESOURCE_LINES = "<RCC><qresource prefix=\"/\">"
for (file, QML_FILES): RESOURCE_LINES += "<file alias=\"qml/$$basename(file)\">$$file</file>"
RESOURCE_LINES += "<file alias=\"qml/qmldir\">$$OUT_PWD/qmldir</file>"
for (shader, SHADERS): RESOURCE_LINES += "<file alias=\"shaders/$$basename(shader).qsb\">$$SHADER_OUT/$$basename(shader).qsb</file>"
I18N_FILES = $$files($$PWD/i18n/*.json)
for (file, I18N_FILES): RESOURCE_LINES += "<file alias=\"i18n/$$basename(file)\">$$file</file>"
TEMPLATE_FILES = $$files($$PWD/templates/*.json)
for (file, TEMPLATE_FILES): RESOURCE_LINES += "<file alias=\"templates/$$basename(file)\">$$file</file>"
LOOK_FILES = $$files($$PWD/looks/*.cube)
for (file, LOOK_FILES): RESOURCE_LINES += "<file alias=\"looks/$$basename(file)\">$$file</file>"
RESOURCE_LINES += "<file alias=\"skill/SKILL.md\">$$PWD/skill/SKILL.md</file>"
RESOURCE_LINES += "<file alias=\"icon.svg\">$$PWD/icon.svg</file>"
RESOURCE_LINES += "</qresource></RCC>"
write_file($$OUT_PWD/premiercro.qrc, RESOURCE_LINES)
RESOURCES += $$OUT_PWD/premiercro.qrc
