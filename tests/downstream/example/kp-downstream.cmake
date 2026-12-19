# The example downstream (tests/downstream/README.md): a module with an engine and a renderer part, under the reserved
# prefix EXAMPLE, and the build's identity. Built by configuring with
#   -DKP_DOWNSTREAM_DIRS=tests/downstream/example;tests/downstream/example-second

kp_downstream_module(example
	ENGINE          example_main.c
	ENGINE_CALLS    EXAMPLE_EngineModule
	RENDERER        example_r_main.c
	RENDERER_CALLS  EXAMPLE_RefModule
	DEFAULTS        example_default.cfg)

kp_downstream_identity(
	NAME            "Example Kingpin"
	VERSION_SUFFIX  "example 0.1"
	FILE_TAG        example)
