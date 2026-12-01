--!nonstrict
barWidget.setGlyph("layout-grid")
barWidget.setText(aurora.tr("title"))

function onClick()
	aurora.togglePanel("agrstudio/bar-builder:builder")
end
