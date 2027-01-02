cmake_minimum_required(VERSION 3.22)
project(AnaliseDeVigas VERSION 0.67.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

option(VIGA_BUILD_TESTS "Compilar os testes" ON)

include(FetchContent)
find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(nlohmann_json)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
# Eigen é só cabeçalhos; quando não instalado, baixa sem usar o CMake dele.
find_package(Eigen3 3.4 QUIET NO_MODULE)
if(NOT Eigen3_FOUND)
  FetchContent_Declare(eigen
    URL https://gitlab.com/libeigen/eigen/-/archive/3.4.0/eigen-3.4.0.tar.gz
    SOURCE_SUBDIR sem-cmake)
  FetchContent_MakeAvailable(eigen)
  add_library(Eigen3::Eigen INTERFACE IMPORTED)
  set_target_properties(Eigen3::Eigen PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${eigen_SOURCE_DIR}")
endif()

# Commit e estado do repositório, regravados a cada compilação.
set(VIGA_GEN_DIR ${CMAKE_BINARY_DIR}/generated)
add_custom_target(viga_build_info
  COMMAND ${CMAKE_COMMAND}
    -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
    -DOUTPUT=${VIGA_GEN_DIR}/BuildInfo.h
    -DVERSION=${PROJECT_VERSION}
    -P ${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake
  BYPRODUCTS ${VIGA_GEN_DIR}/BuildInfo.h
  VERBATIM)

add_library(viga_audit STATIC src/audit/Sha256.cpp src/audit/Audit.cpp)
target_include_directories(viga_audit PUBLIC src)
target_link_libraries(viga_audit PUBLIC nlohmann_json::nlohmann_json)

add_library(viga_core STATIC
  src/core/model/StructuralModel.cpp src/core/model/Loads.cpp src/core/results/Intensity.cpp src/core/model/Fragment.cpp src/core/building/Carry.cpp src/core/units/Number.cpp src/core/sections/Shapes.cpp src/core/sections/Folded.cpp
  src/core/solver/Solver.cpp src/core/solver/Mesh.cpp src/core/solver/Nonlinear.cpp src/core/solver/Spatial.cpp src/core/solver/Modes.cpp src/core/solver/Joints.cpp src/core/combinations/Combinations.cpp src/core/actions/Wind.cpp
    src/core/actions/ShedWind.cpp src/core/actions/Walls.cpp src/core/results/Results.cpp src/core/results/Checks.cpp
  src/core/concrete/Formulas.cpp src/core/concrete/Service.cpp src/core/concrete/Section.cpp src/core/concrete/Column.cpp src/core/concrete/Arrange.cpp src/core/concrete/Supports.cpp src/core/slabs/Slabs.cpp src/core/slabs/Punching.cpp src/core/slabs/Plate.cpp src/core/slabs/Region.cpp src/core/slabs/Floor.cpp src/core/slabs/Ribs.cpp src/core/slabs/MeshDesign.cpp src/core/slabs/FlatFrame.cpp src/core/slabs/SlabDesign.cpp src/core/stairs/Stairs.cpp src/core/stairs/StairDesign.cpp src/core/foundations/FootingDesign.cpp src/core/foundations/Parts.cpp src/core/foundations/Layout.cpp src/core/foundations/Linked.cpp src/core/foundations/PileCap.cpp src/core/foundations/GroundBeams.cpp src/core/foundations/Buried.cpp src/core/foundations/Starters.cpp src/core/foundations/Elastic.cpp src/core/foundations/Raft.cpp src/core/foundations/Strip.cpp src/core/foundations/Beds.cpp src/core/sizing/Sizing.cpp src/core/building/Columns.cpp src/core/building/Facade.cpp src/core/building/TrussRoof.cpp src/core/building/Floors.cpp src/core/building/Length.cpp src/core/works/Work.cpp src/core/works/Common.cpp src/core/works/Earth.cpp src/core/works/Retaining.cpp src/core/works/Corbel.cpp src/core/works/Box.cpp src/core/works/TankAnalysis.cpp src/core/works/Tank.cpp src/core/works/Fields.cpp src/core/works/Building.cpp src/core/steel/Strength.cpp src/core/steel/FiniteStrip.cpp src/core/steel/ColdFormed.cpp src/core/steel/Catalog.cpp src/core/steel/Member.cpp src/core/steel/Bracing.cpp src/core/steel/Composite.cpp src/core/steel/CompositeBeam.cpp src/core/steel/Fabrication.cpp src/core/joints/Parts.cpp src/core/joints/Joint.cpp src/core/joints/Fields.cpp src/core/joints/JointDesign.cpp src/core/drawing/Dxf.cpp src/core/drawing/Plan.cpp src/core/drawing/Sheets.cpp src/core/drawing/Nodes.cpp src/core/drawing/Location.cpp src/core/drawing/PunchingSheet.cpp src/core/drawing/JointSheet.cpp src/core/drawing/CompositeSheet.cpp src/core/drawing/ShopSheet.cpp src/core/concrete/Node.cpp src/core/concrete/Design.cpp src/core/concrete/BeamLayout.cpp src/core/concrete/Takeoff.cpp src/core/concrete/Schedule.cpp src/core/concrete/Cutting.cpp src/core/concrete/Purchase.cpp src/core/concrete/Reference.cpp src/core/concrete/Bill.cpp src/core/export/Xlsx.cpp
  src/persistence/ProjectSerializer.cpp src/persistence/GlobalLibrary.cpp src/persistence/CompoundFile.cpp src/persistence/RobotFile.cpp)
target_include_directories(viga_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(viga_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads PRIVATE Eigen3::Eigen)

add_library(viga_ui STATIC
  src/ui/MainWindow.cpp src/ui/Hotkeys.cpp src/ui/HotkeyDialog.cpp src/ui/HotkeyDialog.h src/ui/ConsiderationsPanel.cpp src/ui/ResultsTable.cpp src/ui/SearchBox.cpp src/ui/Session.cpp src/ui/AnalysisDialog.cpp src/ui/AuditDialog.cpp src/ui/Canvas.cpp
  src/ui/Document.cpp src/ui/Canvas3D.cpp src/ui/Canvas3DResults.cpp src/ui/View3D.cpp src/visualization/Coordinates.cpp src/visualization/Snaps.cpp src/visualization/Solids.cpp src/visualization/Raster.cpp src/ui/PropertiesPanel.cpp src/ui/LibraryDialog.cpp src/ui/SectionPreview.cpp src/visualization/Symbols.cpp src/ui/ResultsText.cpp src/visualization/Diagram.cpp
  src/ui/DetailViews.cpp src/ui/DetailDialog.cpp src/ui/ColumnViews.cpp src/ui/ColumnDialog.cpp src/ui/SlabDialog.cpp src/ui/SlabBearing.cpp src/ui/Report.cpp src/ui/ActionDialogs.cpp src/ui/WindSketch.cpp src/ui/PasteTool.cpp src/ui/SnapMark.cpp src/ui/SnapButton.cpp src/ui/SnapButton.h src/ui/PasteBar.cpp src/ui/GroupPanel.cpp src/ui/Pending.cpp src/ui/CalcSummary.cpp src/ui/NodeDialog.cpp src/ui/Changes.cpp src/ui/SizingDialog.cpp src/ui/CostStudy.cpp src/ui/StudyCharts.cpp src/ui/StudyDialog.cpp src/ui/PurchaseDialog.cpp src/ui/SheetExport.cpp src/ui/MaterialList.cpp src/ui/FootingDialog.cpp src/ui/GroundBeamDialog.cpp src/ui/UnderlayDialog.cpp src/ui/ColumnLinesDialog.cpp src/ui/FloorTypeDialog.cpp src/ui/StairDialog.cpp src/ui/SteelDialog.cpp src/ui/SteelDialog.h src/ui/JointDialog.cpp src/ui/RoofMaker.cpp src/ui/RoofDialog.cpp src/ui/RoofDialog.h src/ui/JointDialog.h src/ui/WorkDialog.cpp
  resources/app.qrc)
target_include_directories(viga_ui PUBLIC src ${VIGA_GEN_DIR})
target_link_libraries(viga_ui PUBLIC Qt6::Widgets viga_audit viga_core)
add_dependencies(viga_ui viga_build_info)

add_executable(AnaliseDeVigas src/app/main.cpp)
if(WIN32)
  enable_language(RC)
  configure_file(resources/app.rc.in ${CMAKE_BINARY_DIR}/generated/app.rc @ONLY)
  target_sources(AnaliseDeVigas PRIVATE ${CMAKE_BINARY_DIR}/generated/app.rc)
endif()
set_target_properties(AnaliseDeVigas PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME SIGMA)
target_link_libraries(AnaliseDeVigas PRIVATE viga_ui)

add_executable(audit_tool tools/audit/audit_tool.cpp)
target_include_directories(audit_tool PRIVATE ${VIGA_GEN_DIR})
target_link_libraries(audit_tool PRIVATE viga_audit)
add_dependencies(audit_tool viga_build_info)

# Medição de tempo de cada versão: cmake --build build --target times
add_executable(times EXCLUDE_FROM_ALL tools/bench/times.cpp)
target_link_libraries(times PRIVATE viga_ui)

if(VIGA_BUILD_TESTS)
  enable_testing()
  find_package(GTest QUIET)
  if(NOT GTest_FOUND)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)  # senão os arquivos dele vão para o pacote
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
    FetchContent_MakeAvailable(googletest)
  endif()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(viga_tests
    tests/main.cpp tests/unit/spatial_test.cpp tests/unit/stability3d_test.cpp tests/unit/column_test.cpp tests/unit/slab_test.cpp tests/unit/mesh_test.cpp tests/unit/ribs_test.cpp tests/ui/ribs_ui_test.cpp tests/ui/free_slab_ui_test.cpp tests/unit/combinations_test.cpp tests/unit/wind_walls_test.cpp
    tests/unit/shed_wind_test.cpp tests/unit/composite_test.cpp tests/unit/encounter_test.cpp tests/unit/raster_test.cpp tests/ui/actions_ui_test.cpp tests/ui/shed_wind_ui_test.cpp tests/ui/composite_ui_test.cpp tests/ui/encounter_ui_test.cpp tests/unit/fragment_test.cpp tests/unit/carry_test.cpp tests/ui/snap_ui_test.cpp tests/unit/torsion_tee_test.cpp tests/unit/audit_test.cpp tests/unit/model_test.cpp tests/integration/project_test.cpp
    tests/ui/main_window_test.cpp tests/ui/interface_ui_test.cpp tests/ui/hotkeys_ui_test.cpp tests/unit/robot_import_test.cpp tests/unit/plan_test.cpp tests/unit/building_test.cpp tests/unit/beds_test.cpp tests/unit/strain_test.cpp tests/unit/works_test.cpp tests/unit/published_test.cpp tests/unit/steel_test.cpp tests/unit/cold_formed_test.cpp tests/unit/purlin_joint_test.cpp tests/unit/truss_joint_test.cpp tests/unit/truss_roof_test.cpp tests/unit/roof_shapes_test.cpp tests/unit/cladding_test.cpp tests/unit/steel_posts_test.cpp tests/unit/buried_test.cpp tests/unit/fabrication_test.cpp tests/unit/joint_test.cpp tests/unit/edge_test.cpp tests/unit/works_building_test.cpp tests/ui/work_ui_test.cpp tests/ui/steel_ui_test.cpp tests/ui/cold_formed_ui_test.cpp tests/ui/roof_ui_test.cpp tests/ui/speed_ui_test.cpp tests/ui/edge_ui_test.cpp tests/ui/joint_ui_test.cpp tests/unit/flat_frame_test.cpp tests/ui/building_ui_test.cpp tests/ui/together_ui_test.cpp tests/ui/underlay_ui_test.cpp tests/ui/robot_ui_test.cpp tests/ui/stability3d_ui_test.cpp tests/ui/column_ui_test.cpp tests/ui/slab_ui_test.cpp tests/ui/report_test.cpp tests/ui/editor_test.cpp tests/ui/library_test.cpp tests/ui/detail_all_ui_test.cpp tests/ui/material_list_test.cpp
    tests/unit/library_model_test.cpp tests/unit/shapes_test.cpp tests/unit/loads_test.cpp tests/ui/loads_ui_test.cpp
    tests/unit/solver_test.cpp tests/ui/results_ui_test.cpp
    tests/unit/diagram_test.cpp tests/unit/validation_test.cpp tests/unit/docs_test.cpp tests/unit/stair_test.cpp tests/ui/stair_ui_test.cpp tests/unit/frame_test.cpp tests/unit/stability_test.cpp tests/unit/frame_generator_test.cpp tests/helpers/Frame.cpp tests/regression/regression_test.cpp tests/ui/diagram_ui_test.cpp tests/ui/frame_ui_test.cpp tests/ui/stability_ui_test.cpp tests/unit/support_test.cpp tests/unit/overload_test.cpp tests/ui/supports_ui_test.cpp tests/unit/checks_test.cpp tests/unit/concrete_test.cpp tests/ui/detail_ui_test.cpp tests/unit/takeoff_test.cpp tests/unit/model3d_test.cpp tests/unit/coordinates_test.cpp tests/ui/view3d_test.cpp tests/ui/copy_paste_ui_test.cpp tests/ui/stress_colors_ui_test.cpp tests/ui/display_ui_test.cpp tests/ui/visibility_ui_test.cpp tests/unit/service_test.cpp tests/unit/footing_test.cpp tests/unit/foundation_test.cpp tests/ui/foundation_ui_test.cpp tests/unit/soil_test.cpp tests/unit/double_steel_test.cpp tests/unit/joints_test.cpp tests/unit/solids_test.cpp tests/ui/service_ui_test.cpp tests/ui/joints_ui_test.cpp tests/ui/solids_ui_test.cpp tests/ui/footing_ui_test.cpp tests/unit/sizing_test.cpp tests/ui/sizing_ui_test.cpp tests/unit/cutting_test.cpp tests/unit/few_types_test.cpp tests/unit/node_test.cpp tests/unit/punching_test.cpp tests/unit/elastic_test.cpp tests/unit/raft_test.cpp tests/ui/raft_ui_test.cpp tests/unit/flat_slab_test.cpp tests/ui/node_ui_test.cpp tests/ui/study_ui_test.cpp tests/ui/sheets_ui_test.cpp)
  target_compile_definitions(viga_tests PRIVATE VIGA_TESTS_DIR="${CMAKE_SOURCE_DIR}/tests")
  target_include_directories(viga_tests PRIVATE tests)
  target_link_libraries(viga_tests PRIVATE viga_ui GTest::gtest Qt6::Test Eigen3::Eigen)
  add_test(NAME viga_tests COMMAND viga_tests)
endif()

# Pacote portátil: tudo na raiz da pasta.
install(TARGETS AnaliseDeVigas RUNTIME DESTINATION .)
install(FILES docs/uso.md DESTINATION . RENAME LEIA-ME.txt)
install(DIRECTORY packaging/licencas DESTINATION .)
# Vigas de exemplo: são os modelos de referência usados nos testes.
file(GLOB VIGA_EXEMPLOS tests/beams/*/*.viga)
install(FILES ${VIGA_EXEMPLOS} DESTINATION exemplos)
install(FILES tests/integration/exemplo_cargas.viga DESTINATION exemplos RENAME viga_com_rotula_e_cargas.viga)
install(FILES tests/integration/exemplo_portico.viga DESTINATION exemplos RENAME portico_simples.viga)
install(FILES tests/integration/exemplo_predio.viga DESTINATION exemplos RENAME predio_3_pavimentos.viga)
  install(FILES tests/integration/exemplo_viga_concreto.viga DESTINATION exemplos RENAME viga_de_concreto_detalhada.viga)
install(FILES tests/integration/exemplo_3d.viga DESTINATION exemplos RENAME predio_3d.viga)
install(FILES tests/integration/exemplo_galpao.viga DESTINATION exemplos RENAME galpao_de_aco.viga)
install(FILES tests/integration/exemplo_piso_misto.viga DESTINATION exemplos RENAME piso_misto.viga)
install(FILES tests/integration/exemplo_tercas_dobradas.viga DESTINATION exemplos RENAME galpao_tercas_dobradas.viga)
install(FILES tests/integration/exemplo_galpao_aco.viga DESTINATION exemplos RENAME galpao_todo_em_aco.viga)
install(FILES tests/integration/exemplo_galpao_beiral.viga DESTINATION exemplos RENAME galpao_escoras_e_beiral.viga)
install(FILES tests/integration/creche_cei_10_salas.viga tests/integration/museu_projeto_da_faculdade.viga tests/integration/museu_versao_do_claude.viga DESTINATION exemplos)
install(FILES tests/integration/exemplo_galpao_fechado.viga DESTINATION exemplos RENAME galpao_fechado_com_portao.viga)
install(FILES tests/integration/exemplo_tesouras_dobradas.viga DESTINATION exemplos RENAME cobertura_com_tesouras.viga)
if(MSVC)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  include(InstallRequiredSystemLibraries)
endif()
