"""Keeps the "RenderPipeline" renderer variable and the pipeline it selects in sync, and queues that pipeline as the output every frame."""

VARIABLE_NAME = "RenderPipeline"
DEFAULT_PIPELINE = "BPT_WITH_NEE"


class RenderPipelineSelector:
    def __init__(self, renderer):
        self._renderer = renderer
        #the options follow the order the modules registered their pipeline types in
        self._types = list(renderer.getRegisteredRenderPipelineTypes())
        default = self._types.index(DEFAULT_PIPELINE) if DEFAULT_PIPELINE in self._types else 0
        self._variable = renderer.registerOptionsVariable(VARIABLE_NAME, default, self._types)
        self._selected_index = None
        self._pipeline = None

    def get_pipeline(self):
        return self._pipeline

    def queue(self):
        index = self._variable.getSelectedOption()
        if index != self._selected_index:
            #dropping the old pipeline lets the renderer shut it down once the GPU is done with it
            self._pipeline = None
            if 0 <= index < len(self._types):
                self._pipeline = self._renderer.createRenderPipeline(self._types[index])
            self._selected_index = index

        if self._pipeline is not None:
            self._renderer.queueRenderPipeline(self._pipeline, order=0, is_output=True)

    def shutdown(self):
        self._pipeline = None
        self._variable = None
