from PySide6.QtWidgets import QDialog, QWidget, QGroupBox, QVBoxLayout, QHBoxLayout, QLabel, QSizePolicy, QDoubleSpinBox, QPushButton, QComboBox, QScrollArea, QFrame, QToolButton
from PySide6.QtGui import QAction
from PySide6.QtCore import Qt, QEvent, QSize


class VerticalScrollArea(QScrollArea):
    """Scroll area for long panels: scrolls vertically only and keeps itself wide enough
    for its content, so rows never get squashed or need a horizontal scrollbar."""

    def __init__(self, parent = None):
        super().__init__(parent)
        self.setWidgetResizable(True)
        self.setFrameShape(QFrame.NoFrame)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)

    def setWidget(self, widget):
        #replaces (and deletes) the previous content widget
        super().setWidget(widget)
        widget.installEventFilter(self)
        self._fit_width()

    def eventFilter(self, obj, event):
        #content was rebuilt/changed size, recompute the width needed for it
        if obj is self.widget() and event.type() == QEvent.LayoutRequest:
            self._fit_width()
        return super().eventFilter(obj, event)

    def sizeHint(self):
        #prefer showing all of the content, but no taller than most of the screen
        widget = self.widget()
        if widget == None:
            return super().sizeHint()

        max_height = int(self.screen().availableGeometry().height() * 0.8)
        height = min(widget.sizeHint().height() + 2 * self.frameWidth(), max_height)
        return QSize(self.minimumWidth(), height)

    def _fit_width(self):
        widget = self.widget()
        if widget == None:
            return

        width = widget.minimumSizeHint().width() + self.verticalScrollBar().sizeHint().width() + 2 * self.frameWidth()
        self.setMinimumWidth(width)
        self.updateGeometry()


class CollapsibleSection(QWidget):
    """Fold menu: clicking the header shows or hides the widgets below it. Sections can contain other sections."""

    INDENT = 16
    ARROW_SIZE = 8

    def __init__(self, title, is_open = False, on_toggled = None, parent = None):
        super().__init__(parent)
        self._on_toggled = on_toggled
        #free space goes below the sections, not into their rows
        self.setSizePolicy(QSizePolicy.Preferred, QSizePolicy.Maximum)

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        self._header = QToolButton()
        self._header.setText(title)
        self._header.setToolButtonStyle(Qt.ToolButtonTextBesideIcon)
        self._header.setIconSize(QSize(self.ARROW_SIZE, self.ARROW_SIZE))
        self._header.setAutoRaise(True)
        self._header.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
        self._header.clicked.connect(self._header_clicked)
        layout.addWidget(self._header)

        self._content = QWidget()
        self._content_layout = QVBoxLayout(self._content)
        self._content_layout.setContentsMargins(self.INDENT, 0, 0, 0)
        self._content_layout.setSpacing(0)
        layout.addWidget(self._content)

        self.set_open(is_open)

    def add_widget(self, widget):
        self._content_layout.addWidget(widget)

    def set_title_bold(self):
        font = self._header.font()
        font.setBold(True)
        self._header.setFont(font)

    def is_open(self):
        return self._is_open

    def set_open(self, is_open):
        self._is_open = is_open
        self._content.setVisible(is_open)
        self._header.setArrowType(Qt.DownArrow if is_open else Qt.RightArrow)

    def _header_clicked(self):
        self.set_open(not self._is_open)
        if self._on_toggled != None:
            self._on_toggled(self._is_open)


class CompactDoubleSpinBox(QDoubleSpinBox):
    """QDoubleSpinBox that only shows the decimals a value needs (0.5 instead of 0.500000).
    decimals() still sets the precision, so more digits can be typed in when needed."""

    def textFromValue(self, value):
        locale = self.locale()
        text = locale.toString(float(value), 'f', self.decimals())
        if not self.isGroupSeparatorShown():
            text = text.replace(locale.groupSeparator(), "")

        decimal_point = locale.decimalPoint()
        if decimal_point in text:
            text = text.rstrip("0").rstrip(decimal_point)

        if text in ("", "-0"):
            text = "0"
        return text


class NumericValuesUI(QWidget):
    def __init__(self, parent, numbers_count, decimals_count, name = None, on_change_callback = None):
        super().__init__(parent)

        layout = QHBoxLayout(self)

        if name != None:
            layout.addWidget(QLabel(name))

        self.setSizePolicy(
            QSizePolicy.MinimumExpanding,
            QSizePolicy.MinimumExpanding
        )

        self._numbers_count = numbers_count
        self._spinBoxes = []

        for i in range(numbers_count):
            sb = CompactDoubleSpinBox()
            sb.setDecimals(decimals_count)
            sb.valueChanged.connect(self.value_changed)
            layout.addWidget(sb)
            self._spinBoxes.append(sb)

        self._on_change = on_change_callback
        self.setLayout(layout)

    def set_on_change_callback(self, cb):
        self._on_change = cb

    def set_limits(self, limitsMin, limitsMax):
        for i in range(self._numbers_count):
            sb = self._spinBoxes[i]
            sb.setMinimum(limitsMin[i]) 
            sb.setMaximum(limitsMax[i])  

            
    def set_values(self, values):
        for i in range(self._numbers_count):
            sb = self._spinBoxes[i]
            sb.setValue(values[i]) 

    def get_values(self):
        values = []
        for i in range(self._numbers_count):
            sb = self._spinBoxes[i]
            values.append(sb.value())
        return values

    def get_values_int(self):
        values = []
        for i in range(self._numbers_count):
            sb = self._spinBoxes[i]
            values.append(int(sb.value()))
        return values

    def get_numbers_count(self):
        return self._numbers_count

    def value_changed(self, val):
        if self._on_change != None:
           self._on_change(self.get_values())
