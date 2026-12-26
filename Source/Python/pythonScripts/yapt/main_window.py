from PySide6.QtWidgets import QMainWindow, QWidget, QFileDialog, QVBoxLayout
from PySide6.QtGui import QAction, QActionGroup, QPalette, QColor
from yapt.renderer_vars_window import RendererVarsWindow
from yapt.objects_dialog import ObjectsDialog
from yapt.screenshot_dialog import ScreenshotDialog
from yapt.scene_loader import SceneLoader
from yapt.settings import ASSET_PATH, MESHLET_MODE, MESHLET_MODES
import os
import traceback
from pathlib import Path

class MainWindow(QMainWindow):
    def __init__(self, app):
        super().__init__()
        self._app = app
        self._scene_input_locked = False
        self.setGeometry(100, 100, 1920, 1080)
        self._update_title()
        self.set_dark_theme()
        self.create_menu()
        self.setup_render_area()
        self.show()
        self.sizeChanged = True

        self._objects_dialog = None
        self._rvars_window = None
        self._screenshot_dialog = None
    #UI
    def set_dark_theme(self):
        lightColor = "#a2ff00"
        backgroundColor = QColor(30, 30, 30)
        baseColor = QColor(40, 40, 40)
        alternateBase = QColor(50, 50, 50)

        palette = QPalette()
        palette.setColor(QPalette.Window,backgroundColor)  
        palette.setColor(QPalette.WindowText, lightColor)  
        palette.setColor(QPalette.Base, QColor(40, 40, 40))  
        palette.setColor(QPalette.AlternateBase, alternateBase)
        palette.setColor(QPalette.ToolTipBase, lightColor)
        palette.setColor(QPalette.ToolTipText, backgroundColor)
        palette.setColor(QPalette.Text, lightColor)
        palette.setColor(QPalette.Button, alternateBase)
        palette.setColor(QPalette.ButtonText, lightColor)
        palette.setColor(QPalette.Highlight, lightColor) 
        palette.setColor(QPalette.HighlightedText, backgroundColor)
        self._app.get_qt_app().setPalette(palette)
        self._app.get_qt_app().setStyleSheet(f"""
                QMenu {{
                    background-color: {baseColor.name()}; 
                    color: {lightColor}; 
                }}
                QMenu::item:selected {{
                    background-color: {lightColor}; 
                    color: {baseColor.name()};
                }}
            """)

    def create_menu(self):
        menu_bar = self.menuBar()
        
        # File Menu
        file_menu = menu_bar.addMenu("File")
        run_script_action = QAction("Run Script", self)
        run_script_action.triggered.connect(self.run_script)
        open_scene_action = QAction("Open Scene", self)
        open_scene_action.triggered.connect(self.open_scene)
        exit_action = QAction("Exit", self)
        exit_action.triggered.connect(self.exit)
        file_menu.addAction(run_script_action)
        file_menu.addAction(open_scene_action)
        file_menu.addAction(exit_action)
        
        # Options Menu
        options_menu = menu_bar.addMenu("Options")
        rvars_action = QAction("RenderVars", self)
        rvars_action.triggered.connect(self.show_rvars)
        options_menu.addAction(rvars_action)
        objects_action = QAction("Objects", self)
        objects_action.triggered.connect(self.show_objects_dialog)
        options_menu.addAction(objects_action)
        screenshot_action = QAction("Screenshot", self)
        screenshot_action.triggered.connect(self.show_screenshot_dialog)
        options_menu.addAction(screenshot_action)
        options_menu.addSeparator()
        self._lock_input_action = QAction("Lock Scene Input", self)
        self._lock_input_action.setCheckable(True)
        self._lock_input_action.setShortcut("Ctrl+L")
        self._lock_input_action.setToolTip("Ignore camera mouse and keyboard input to prevent accidental movement")
        self._lock_input_action.triggered.connect(self.set_scene_input_locked)
        options_menu.addAction(self._lock_input_action)
        self._stop_animations_action = QAction("Stop animations", self)
        self._stop_animations_action.setCheckable(True)
        self._stop_animations_action.setShortcut("Ctrl+P")
        self._stop_animations_action.setToolTip("Hold every character in its current pose")
        self._stop_animations_action.triggered.connect(self.toggle_animations)
        options_menu.addAction(self._stop_animations_action)
        #the variable may have been changed somewhere else
        options_menu.aboutToShow.connect(lambda: self._stop_animations_action.setChecked(not self._app.get_scene().is_animation_playing()))
        options_menu.setToolTipsVisible(True)

        # Settings Menu
        settings_menu = menu_bar.addMenu("Settings")
        meshlets_menu = settings_menu.addMenu("Meshlets")
        meshlets_menu.setToolTipsVisible(True)
        meshlet_group = QActionGroup(self)
        meshlet_group.setExclusive(True)
        meshlet_tooltips = {
            "async": "Build meshlets in the background, meshes appear once done",
            "sync": "Build meshlets while loading",
            "off": "No meshlets, each submesh is a single meshlet",
        }
        for mode in MESHLET_MODES:
            action = QAction(mode, self)
            action.setCheckable(True)
            #Resources doesn't exist yet when the menu is built, it starts from the same setting
            action.setChecked(mode == MESHLET_MODE)
            action.setToolTip(meshlet_tooltips[mode] + ". Applies to scenes loaded after toggling.")
            action.triggered.connect(lambda checked, m=mode: self.set_meshlet_mode(m))
            meshlet_group.addAction(action)
            meshlets_menu.addAction(action)
        settings_menu.setToolTipsVisible(True)

    def setup_render_area(self):
        self._renderAreaWidget = QWidget()
        self.setCentralWidget(self._renderAreaWidget)

    def get_render_area_widget(self):
        return self._renderAreaWidget

    def run_script(self):
        openPath = self._get_default_open_path()
        file_name, _ = QFileDialog.getOpenFileName(self, "Open Python Script", str(openPath), "Text Files (*.py);;All Files (*)")
        if(file_name):
            try:
                with open(file_name, 'r') as f:
                        script_content = f.read()
                context = { 
                    "yapt_instance" : self._app
                }
                exec(script_content, context, context)
                #locals_["yapt_instance"] = self._app
                #exec(script_content, globals(), locals_)
            except FileNotFoundError:
                print("The script file was not found.")
            except Exception as e:
                print(f"An error occurred: {e}")
                traceback.print_exc()
    
    def open_scene(self):
        openPath = self._get_default_scene_path()
        file_name, _ = QFileDialog.getOpenFileName(self, "Open Scene", str(openPath), " gltf(*.glb *.gltf);;All Files (*)")
        if(file_name):
            resources = self._app.get_resources()
            renderer = self._app.get_renderer()
            scene = self._app.get_scene()

            sceneLoader = SceneLoader(resources, scene, renderer)
            sceneLoader.load_scene_gltf(os.path.abspath(file_name))

    def set_scene_input_locked(self, locked):
        self._scene_input_locked = bool(locked)
        self._lock_input_action.setChecked(self._scene_input_locked)
        if self._scene_input_locked:
            #drop keys held down and mouse movement queued before locking
            self._app.get_camera_controller().reset_input()
        self._update_title()

    def toggle_animations(self):
        playing = not self._app.get_scene().is_animation_playing()
        self._app.get_scene().set_animation_playing(playing)
        self._stop_animations_action.setChecked(not playing)

    def is_scene_input_locked(self):
        return self._scene_input_locked

    def _update_title(self):
        self.setWindowTitle("YAPT [Scene input locked]" if self._scene_input_locked else "YAPT")

    def set_meshlet_mode(self, mode):
        self._app.get_resources().set_meshlet_mode(mode)
        print(f"meshlet mode '{mode}' for subsequently loaded scenes")

    def show_rvars(self):
        if self._rvars_window == None:
            self._rvars_window = RendererVarsWindow(self, self._app.get_renderer())
        self._rvars_window.setup()
        self._rvars_window.show()

    def show_objects_dialog(self):

        if self._objects_dialog == None:
            self._objects_dialog = ObjectsDialog(self, self._app.get_scene(), self._app.get_renderer(), self._app.get_resources())

        self._objects_dialog.refresh()
        self._objects_dialog.show()

    def show_screenshot_dialog(self):

        if self._screenshot_dialog == None:
            self._screenshot_dialog = ScreenshotDialog(self, self._app.get_screenshot_controller())

        self._screenshot_dialog.refresh()
        self._screenshot_dialog.show()

    def closeEvent(self, event):

        if self._rvars_window != None:
            self._rvars_window.setParent(None)

        if self._objects_dialog != None:
            self._objects_dialog.setParent(None)

        if self._screenshot_dialog != None:
            self._screenshot_dialog.setParent(None)

        self._rvars_window = None
        self._objects_dialog = None
        self._screenshot_dialog = None

        self._app.shutdown()
        super().closeEvent(event)

    def exit(self):
        self.close()

    #events
    def resizeEvent(self, event):
        self.sizeChanged = True

    def mousePressEvent(self, event):
        if self._scene_input_locked: return
        self._app.get_camera_controller().mousePressEvent(event)

    def mouseReleaseEvent(self, event):
        if self._scene_input_locked: return
        self._app.get_camera_controller().mouseReleaseEvent(event)

    def mouseMoveEvent(self, event):
        if self._scene_input_locked: return
        self._app.get_camera_controller().mouseMoveEvent(event)

    def keyPressEvent(self, event):
        if self._scene_input_locked: return
        self._app.get_camera_controller().keyPressEvent(event)

    def keyReleaseEvent(self, event):
        if self._scene_input_locked: return
        self._app.get_camera_controller().keyReleaseEvent(event)


    def _get_default_open_path(self):
        return Path(str(Path(os.path.abspath(__file__)).parent.parent) + "/examples")

    def _get_default_scene_path(self):
        return ASSET_PATH if ASSET_PATH.is_dir() else self._get_default_open_path()