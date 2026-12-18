include("C:/Users/rajio/OneDrive/Desktop/gui/working/build/Desktop_Qt_6_12_1_MinGW_64_bit_Debug/.qt/QtDeploySupport.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/working-plugins.cmake" OPTIONAL)
set(__QT_DEPLOY_I18N_CATALOGS "qtbase;qtserialport")

qt6_deploy_runtime_dependencies(
    EXECUTABLE "C:/Users/rajio/OneDrive/Desktop/gui/working/build/Desktop_Qt_6_12_1_MinGW_64_bit_Debug/working.exe"
    GENERATE_QT_CONF
)
