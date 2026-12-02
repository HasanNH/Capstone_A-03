# core/ identik di varian A dan B, board/ berbeda.
# REQUIRES sengaja tidak ditulis: komponen main otomatis bergantung pada semua komponen build.
idf_component_register(SRC_DIRS "." "core" "board"
                       INCLUDE_DIRS "." "core" "board")
