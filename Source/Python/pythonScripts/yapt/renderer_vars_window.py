from PySide6.QtWidgets import QDialog, QWidget, QVBoxLayout, QHBoxLayout, QLabel, QSizePolicy, QPushButton, QComboBox
from py_yapt import RendererVariableType
from yapt.render_pipeline_selector import VARIABLE_NAME as PIPELINE_VARIABLE
from yapt.ui_utility import CollapsibleSection, NumericValuesUI, VerticalScrollArea

COMMON_SECTION = "Common"
PIPELINE_SECTION = "Renderpipeline settings"
DEBUG_GROUP = "_DEBUG"
#their content goes directly into the main section
HOISTED_GROUPS = ("Generic", "Realtime")


def split_variables(names, pipeline_variables, pipeline):
    """Returns the names that are common to all pipelines and the ones that only some pipelines, including the given one, read.
    pipeline_variables has the names and groups that each pipeline type declares."""
    common = []
    specific = []
    for name in names:
        users = [p for p, declared in pipeline_variables.items() if any(name == d or name.startswith(d + ".") for d in declared)]
        if len(users) in (0, len(pipeline_variables)):
            common.append(name)
        elif pipeline in users:
            specific.append(name)
    return common, specific


class VariableGroup:
    def __init__(self):
        self.variables = []
        self.groups = {}

    def add(self, name):
        *path, label = name.split('.')
        if path and path[0] in HOISTED_GROUPS:
            path = path[1:]

        group = self
        for part in path:
            group = group.groups.setdefault(part, VariableGroup())
        group.variables.append((label, name))


class RendererVariableUI(QWidget):
    def __init__(self, parent, label, name, renderervar):
        super().__init__(parent)
        self._r_var = renderervar
        self.setToolTip(name)
        layout = QHBoxLayout(self)
        layout.addWidget(QLabel(label))
        self.setSizePolicy(
            QSizePolicy.MinimumExpanding,
            QSizePolicy.MinimumExpanding
        )
        rvar = self._r_var

        needsApplyButton = True

        if(rvar.getType() == RendererVariableType.FLOAT):
            self._setup_float_var(layout)
        elif(rvar.getType() == RendererVariableType.INT):
            self._setup_int_var(layout)
        elif(rvar.getType() == RendererVariableType.TEXTURE):
            self._setup_tex_var(layout)
            needsApplyButton = False
        elif(rvar.getType() == RendererVariableType.BUFFER):
            self._setup_buff_var(layout)
            needsApplyButton = False
        elif(rvar.getType() == RendererVariableType.OPTIONS):
            self._setup_options_var(layout)
            needsApplyButton = False

        if needsApplyButton:
            button = QPushButton("\u2713")
            #enter in any field of the window would click the first button otherwise
            button.setAutoDefault(False)
            button.clicked.connect(self.apply)
            layout.addWidget(button)

        self.setLayout(layout)

    def apply(self):
        self._applyFunc()


    def _apply_float(self):
        rval = self._r_var
        rval.setFromFloatArray(self._numbers_ui.get_values())

    def _apply_int(self):
        rval = self._r_var
        rval.setFromIntArray(self._numbers_ui.get_values_int())
        
    def _setup_float_var(self, layout):
        
        rvar = self._r_var
        values = rvar.getAsFloatArray()
        limits = rvar.getLimitsFloat()

        self._numbers_ui = NumericValuesUI(self, len(values), 6)
        self._numbers_ui.set_limits(limits[0], limits[1])
        self._numbers_ui.set_values(values)
        layout.addWidget(self._numbers_ui)
        self._applyFunc = self._apply_float

    def _setup_int_var(self, layout):
        rvar = self._r_var
        values = rvar.getAsIntArray()
        limits = rvar.getLimitsInt()

        self._numbers_ui = NumericValuesUI(self, len(values), 0)
        self._numbers_ui.set_limits(limits[0], limits[1])
        self._numbers_ui.set_values(values)
        layout.addWidget(self._numbers_ui)
        self._applyFunc = self._apply_int

    def _setup_tex_var(self, layout):
        rvar = self._r_var
        tex = rvar.getTexture()
        name = "None"
        if(tex):
            name = tex.getName()
        self._res_name = QLabel(name)
        layout.addWidget(self._res_name)

    def _setup_buff_var(self, layout):
        rvar = self._r_var
        buff = rvar.getBuffer()
        name = "None"
        if(buff):
            name = buff.getName()
        self._res_name = QLabel(name)
        layout.addWidget(self._res_name)


    def _selection_index_changed(self, index):
        rval = self._r_var
        rval.setSelectedOption(index)

    def _setup_options_var(self, layout):
        rvar = self._r_var
        options = rvar.getOptions()
        selected_index = rvar.getSelectedOption()
        
        self._dropdown = QComboBox()
        self._dropdown.addItems(options) 
        self._dropdown.setCurrentIndex(selected_index)
        self._dropdown.currentIndexChanged.connect(self._selection_index_changed)
        layout.addWidget(self._dropdown)

    def refresh_selected_option(self):
        self._dropdown.setCurrentIndex(self._r_var.getSelectedOption())


class RendererVarsWindow(QDialog):
    def __init__(self, parent, app):
        super().__init__(parent)
        self._app = app
        self._renderer = app.get_renderer()
        self._pipeline_variable = self._renderer.getRendererVariable(PIPELINE_VARIABLE)
        self._shown_pipeline = None
        self._pipeline_section = None
        #by path, kept when the sections are created again
        self._open_sections = {COMMON_SECTION: True, PIPELINE_SECTION: True}

        self.setWindowTitle("Renderer Variables")
        self.setSizePolicy(
            QSizePolicy.MinimumExpanding,
            QSizePolicy.MinimumExpanding
        )

        dialogLayout = QVBoxLayout(self)
        self._pipeline_ui = RendererVariableUI(self, "Render pipeline", PIPELINE_VARIABLE, self._pipeline_variable)
        self._pipeline_ui.setSizePolicy(QSizePolicy.MinimumExpanding, QSizePolicy.Fixed)
        dialogLayout.addWidget(self._pipeline_ui)
        self._scroll_area = VerticalScrollArea(self)
        dialogLayout.addWidget(self._scroll_area)
        self.setLayout(dialogLayout)
        self.resize(500, int(self.screen().availableGeometry().height() * 0.6))

    def setup(self):
        content = QWidget()
        self._content_layout = QVBoxLayout(content)
        content.setLayout(self._content_layout)

        common, _ = self._split_variables(None)
        self._content_layout.addWidget(self._create_section(COMMON_SECTION, common))
        self._content_layout.addStretch()
        self._pipeline_section = None
        self._show_pipeline(self._get_selected_pipeline())

        #replaces (and deletes) the previously shown variables
        self._scroll_area.setWidget(content)

    def showEvent(self, event):
        super().showEvent(event)
        self._app.add_tick_listener(self._tick)

    def hideEvent(self, event):
        super().hideEvent(event)
        self._app.remove_tick_listener(self._tick)

    def _tick(self, dt):
        #the pipeline may be changed by a script too
        pipeline = self._get_selected_pipeline()
        if pipeline != self._shown_pipeline:
            self._show_pipeline(pipeline)

    def _get_selected_pipeline(self):
        options = self._pipeline_variable.getOptions()
        index = self._pipeline_variable.getSelectedOption()
        return options[index] if 0 <= index < len(options) else None

    def _split_variables(self, pipeline):
        names = [name for name in self._renderer.getAllRendererVariableNames() if name != PIPELINE_VARIABLE]
        pipeline_variables = {p: self._renderer.getRenderPipelineVariables(p) for p in self._renderer.getRegisteredRenderPipelineTypes()}
        return split_variables(names, pipeline_variables, pipeline)

    def _show_pipeline(self, pipeline):
        self._shown_pipeline = pipeline
        self._pipeline_ui.refresh_selected_option()

        if self._pipeline_section != None:
            self._content_layout.removeWidget(self._pipeline_section)
            self._pipeline_section.hide()
            self._pipeline_section.deleteLater()

        _, specific = self._split_variables(pipeline)
        self._pipeline_section = self._create_section(PIPELINE_SECTION, specific)
        self._content_layout.insertWidget(1, self._pipeline_section)

    def _create_section(self, title, names):
        root = VariableGroup()
        for name in names:
            root.add(name)
        section = self._create_group_section(title, title, root)
        section.set_title_bold()
        return section

    def _create_group_section(self, title, path, group):
        section = CollapsibleSection(title, self._open_sections.get(path, False), lambda is_open: self._open_sections.update({path: is_open}))
        for label, name in group.variables:
            section.add_widget(RendererVariableUI(section, label, name, self._renderer.getRendererVariable(name)))
        for part in sorted(group.groups, key=lambda part: (part == DEBUG_GROUP, part)):
            section.add_widget(self._create_group_section("Debug" if part == DEBUG_GROUP else part, path + "." + part, group.groups[part]))
        return section
