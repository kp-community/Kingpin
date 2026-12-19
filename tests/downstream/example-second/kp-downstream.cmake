# The second module of the example downstream (tests/downstream/README.md): named after example in the build input, so
# its calls come second, and its shutdown first.

kp_downstream_module(example_second
	ENGINE          example_second_main.c
	ENGINE_CALLS    EXAMPLE_SecondEngineModule
	RENDERER        example_second_r_main.c
	RENDERER_CALLS  EXAMPLE_SecondRefModule)
